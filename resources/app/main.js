const { app, BrowserWindow, ipcMain } = require('electron');
const { spawn } = require('child_process');
const readline = require('readline');
const path = require('path');
const fs = require('fs');

let mainWindow = null;
let serialBridge = null;
let rttBridge = null;
let logicProcess = null;
let nextRequestId = 1;
const pendingRequests = new Map();

function createWindow() {
  app.setName('LBView 嵌入式调试助手');

  mainWindow = new BrowserWindow({
    width: 1280,
    height: 800,
    minWidth: 1024,
    minHeight: 600,
    title: 'LBView 嵌入式调试助手',
    backgroundColor: '#1a1a2e',
    autoHideMenuBar: true,
    webPreferences: {
      contextIsolation: false,
      nodeIntegration: true,
      devTools: true // 允许打开开发者工具
    }
  });

  mainWindow.loadFile(path.join(__dirname, 'src', 'index.html'));

  // 按F12或Ctrl+Shift+I打开开发者工具
  mainWindow.webContents.on('before-input-event', (event, input) => {
    if (input.key === 'F12' || (input.control && input.shift && input.key.toLowerCase() === 'i')) {
      mainWindow.webContents.toggleDevTools();
    }
  });
}

function getSerialBridgePath() {
  const packagedPath = path.join(process.resourcesPath, 'serial-bridge', 'LBView.SerialBridge.exe');
  if (fs.existsSync(packagedPath)) {
    return packagedPath;
  }

  const devPath = path.join(__dirname, 'native', 'LBView.SerialBridge', 'bin', 'Release', 'net10.0', 'win-x64', 'publish', 'LBView.SerialBridge.exe');
  if (fs.existsSync(devPath)) {
    return devPath;
  }

  return path.join(__dirname, 'native', 'LBView.SerialBridge', 'bin', 'Release', 'net10.0', 'win-x64', 'LBView.SerialBridge.exe');
}

function getRttBridgePath() {
  const packagedPath = path.join(process.resourcesPath, 'rtt-bridge', 'LBView.RttBridge.exe');
  if (fs.existsSync(packagedPath)) {
    return packagedPath;
  }

  return path.join(__dirname, 'native', 'LBView.RttBridge', 'bin', 'LBView.RttBridge.exe');
}

function getBundledJlinkDllPath() {
  const packagedPath = path.join(process.resourcesPath, 'jlink', 'JLinkARM.dll');
  if (fs.existsSync(packagedPath)) {
    return packagedPath;
  }

  const devPath = path.join(__dirname, 'native', 'jlink', 'JLinkARM.dll');
  if (fs.existsSync(devPath)) {
    return devPath;
  }

  return '';
}

function resolveJlinkDllPath(inputPath) {
  if (inputPath && fs.existsSync(inputPath)) {
    return inputPath;
  }
  const bundledPath = getBundledJlinkDllPath();
  return bundledPath || inputPath || '';
}

function ensureSerialBridge() {
  if (serialBridge && !serialBridge.killed) {
    return serialBridge;
  }

  const bridgePath = getSerialBridgePath();
  serialBridge = spawn(bridgePath, [], {
    cwd: path.dirname(bridgePath),
    stdio: ['pipe', 'pipe', 'pipe'],
    windowsHide: true
  });

  const lines = readline.createInterface({ input: serialBridge.stdout });
  lines.on('line', line => {
    if (!line.trim()) {
      return;
    }

    try {
      const message = JSON.parse(line);
      if (message.type === 'reply') {
        const pending = pendingRequests.get(message.id);
        if (pending) {
          pendingRequests.delete(message.id);
          if (message.ok) {
            pending.resolve(message.payload || {});
          } else {
            pending.reject(new Error(message.error || '串口操作失败'));
          }
        }
        return;
      }

      if (message.type === 'event' && mainWindow) {
        mainWindow.webContents.send('serial-event', {
          eventName: message.eventName,
          payload: message.payload || {}
        });
      }
    } catch (error) {
      console.error('Serial bridge parse error:', error, line);
    }
  });

  serialBridge.stderr.on('data', data => {
    console.error(`Serial bridge: ${data}`);
  });

  serialBridge.on('exit', () => {
    for (const pending of pendingRequests.values()) {
      pending.reject(new Error('串口后台服务已退出'));
    }
    pendingRequests.clear();
    serialBridge = null;
  });

  return serialBridge;
}

function sendSerialCommand(cmd, payload = {}) {
  const process = ensureSerialBridge();
  const id = String(nextRequestId++);
  const request = { id, cmd, ...payload };

  return new Promise((resolve, reject) => {
    if (!process.stdin.writable) {
      reject(new Error('串口后台服务不可用'));
      return;
    }
    pendingRequests.set(id, { resolve, reject });
    process.stdin.write(`${JSON.stringify(request)}\n`, 'utf8', error => {
      if (error) {
        pendingRequests.delete(id);
        reject(error);
      }
    });
  });
}

function ensureRttBridge() {
  if (rttBridge && !rttBridge.killed) {
    return rttBridge;
  }

  const bridgePath = getRttBridgePath();
  if (!fs.existsSync(bridgePath)) {
    throw new Error(`找不到 RTT 后台程序: ${bridgePath}`);
  }

  rttBridge = spawn(bridgePath, [], {
    cwd: path.dirname(bridgePath),
    stdio: ['pipe', 'pipe', 'pipe'],
    windowsHide: true
  });

  const lines = readline.createInterface({ input: rttBridge.stdout });
  lines.on('line', line => {
    if (!line.trim()) {
      return;
    }

    try {
      const message = JSON.parse(line);
      if (message.type === 'event') {
        mainWindow?.webContents.send('rtt-event', {
          eventName: message.eventName,
          payload: message.payload || {}
        });
      }
    } catch (_error) {
      if (mainWindow && !mainWindow.isDestroyed()) {
        mainWindow.webContents.send('rtt-event', {
          eventName: 'error',
          payload: { message: line }
        });
      }
    }
  });

  rttBridge.stderr.on('data', data => {
    if (mainWindow && !mainWindow.isDestroyed()) {
      mainWindow.webContents.send('rtt-event', {
        eventName: 'error',
        payload: { message: data.toString('utf8') }
      });
    }
  });

  rttBridge.on('exit', code => {
    if (mainWindow && !mainWindow.isDestroyed()) {
      mainWindow.webContents.send('rtt-event', {
        eventName: 'closed',
        payload: { code }
      });
    }
    rttBridge = null;
  });

  return rttBridge;
}

ipcMain.handle('serial-list', async () => {
  return await sendSerialCommand('list');
});

ipcMain.handle('serial-open', async (_event, portId, config) => {
  return await sendSerialCommand('open', { portId, config });
});

ipcMain.handle('serial-close', async (_event, portId) => {
  return await sendSerialCommand('close', { portId });
});

ipcMain.handle('serial-close-all', async () => {
  return await sendSerialCommand('close-all');
});

ipcMain.handle('serial-write', async (_event, portId, data) => {
  return await sendSerialCommand('write', { portId, data });
});

ipcMain.handle('jlink-info', async () => {
  const dllPath = getBundledJlinkDllPath();
  const baseDir = dllPath ? path.dirname(dllPath) : '';
  return {
    dllPath,
    driverInstaller: baseDir ? path.join(baseDir, 'USBDriver', 'InstDrivers.exe') : ''
  };
});

ipcMain.handle('rtt-start', async (_event, options) => {
  const process = ensureRttBridge();
  if (!process.stdin.writable) {
    throw new Error('RTT后台服务不可用');
  }
  const resolvedOptions = { ...(options || {}) };
  resolvedOptions.dllPath = resolveJlinkDllPath(resolvedOptions.dllPath);
  const config = Buffer.from(JSON.stringify(resolvedOptions), 'utf8').toString('base64');
  process.stdin.write(`START\t${config}\n`, 'utf8');
  return { started: true };
});

ipcMain.handle('rtt-stop', async () => {
  if (rttBridge && !rttBridge.killed && rttBridge.stdin.writable) {
    rttBridge.stdin.write('STOP\n', 'utf8');
  }
  return { stopped: true };
});

ipcMain.handle('rtt-write', async (_event, data) => {
  const process = ensureRttBridge();
  if (!process.stdin.writable) {
    throw new Error('RTT后台服务不可用');
  }
  process.stdin.write(`WRITE\t${data}\n`, 'utf8');
  return { written: true };
});

// ====== 逻辑分析仪 (sigrok-cli) ======
const getSigrokPaths = () => {
  const isPackaged = app.isPackaged;
  const basePath = isPackaged
    ? path.join(process.resourcesPath, 'sigrok-cli')
    : path.join(__dirname, 'native', 'sigrok-cli');
  return {
    sigrokPath: path.join(basePath, 'sigrok-cli.exe'),
    zadigPath: path.join(basePath, 'zadig.exe'),
    cwd: basePath
  };
};

ipcMain.handle('logic-scan', async () => {
  return new Promise((resolve) => {
    const { sigrokPath, cwd } = getSigrokPaths();
    if (!fs.existsSync(sigrokPath)) {
      resolve({ success: false, error: '找不到 sigrok-cli.exe，请确保程序包完整' });
      return;
    }
    const scanProcess = spawn(sigrokPath, ['--driver=fx2lafw', '--scan'], {
      cwd,
      windowsHide: true
    });
    let stdout = '';
    scanProcess.stdout.on('data', data => { stdout += data.toString(); });
    scanProcess.on('close', (code) => {
      if (code === 0 && stdout.toLowerCase().includes('fx2lafw')) {
        const lines = stdout.split('\n').map(l => l.trim()).filter(Boolean);
        const deviceLine = lines.find(l => l.toLowerCase().includes('fx2lafw')) || 'Saleae Logic 兼容设备';
        resolve({ success: true, device: deviceLine });
      } else {
        resolve({ success: false, error: '未检测到兼容的逻辑分析仪设备' });
      }
    });
    scanProcess.on('error', err => {
      resolve({ success: false, error: err.message });
    });
  });
});

ipcMain.handle('logic-start', async (event, { sampleRate, triggerChannel, triggerEdge, limitType, limitValue }) => {
  return new Promise((resolve, reject) => {
    if (logicProcess) {
      reject(new Error('Logic capture already running'));
      return;
    }
    const { sigrokPath, cwd } = getSigrokPaths();
    if (!fs.existsSync(sigrokPath)) {
      reject(new Error('找不到 sigrok-cli.exe，请确保程序包完整'));
      return;
    }
    const args = [
      '--driver=fx2lafw',
      `--config=samplerate=${sampleRate}`,
      '-O', 'binary'
    ];
    if (limitType === 'samples') {
      args.push(`--samples=${limitValue}`);
    } else if (limitType === 'time') {
      args.push(`--time=${limitValue}`);
    } else if (limitType === 'continuous') {
      args.push('--continuous');
    }

    if (triggerChannel && triggerChannel !== 'none') {
      args.push('--triggers', `${triggerChannel}=${triggerEdge || 'f'}`);
    }
    logicProcess = spawn(sigrokPath, args, {
      cwd,
      windowsHide: true
    });
    const chunks = [];
    let continuousChunks = [];
    let continuousInterval = null;
    let stderrText = '';

    if (limitType === 'continuous') {
      continuousInterval = setInterval(() => {
        if (continuousChunks.length > 0) {
          const buf = Buffer.concat(continuousChunks);
          continuousChunks = [];
          event.sender.send('logic-data-chunk', buf);
        }
      }, 100);
    }

    logicProcess.stdout.on('data', data => {
      if (limitType === 'continuous') {
        continuousChunks.push(data);
      } else {
        chunks.push(data);
      }
    });
    logicProcess.stderr.on('data', data => {
      stderrText += data.toString();
      console.error(`sigrok-cli stderr: ${data}`);
    });
    logicProcess.on('exit', (code) => {
      logicProcess = null;
      if (continuousInterval) {
        clearInterval(continuousInterval);
      }

      if (limitType === 'continuous') {
        if (continuousChunks.length > 0) {
          const buf = Buffer.concat(continuousChunks);
          event.sender.send('logic-data-chunk', buf);
        }
        resolve({ success: true, continuous: true });
        return;
      }

      const resultBuffer = Buffer.concat(chunks);
      if (code !== 0 && code !== null && resultBuffer.length === 0) {
        reject(new Error(stderrText.trim() || `sigrok-cli exited with code ${code}`));
        return;
      }
      let cleanBuffer = resultBuffer;
      if (limitType === 'samples' && resultBuffer.length > limitValue) {
        cleanBuffer = resultBuffer.slice(0, limitValue);
      } else if (resultBuffer.length >= 22) {
        cleanBuffer = resultBuffer.slice(0, resultBuffer.length - 22);
      }
      resolve({
        code,
        data: cleanBuffer.toString('base64'),
        length: cleanBuffer.length
      });
    });
    logicProcess.on('error', err => {
      logicProcess = null;
      if (continuousInterval) {
        clearInterval(continuousInterval);
      }
      reject(err);
    });
  });
});

ipcMain.handle('logic-stop', async () => {
  if (logicProcess) {
    logicProcess.kill();
    return { stopped: true };
  }
  return { stopped: false };
});

ipcMain.handle('logic-open-zadig', async () => {
  const { zadigPath, cwd } = getSigrokPaths();
  if (fs.existsSync(zadigPath)) {
    spawn(zadigPath, [], {
      cwd,
      detached: true,
      stdio: 'ignore'
    }).unref();
    return { success: true };
  }
  throw new Error('找不到 Zadig 驱动安装程序');
});

app.whenReady().then(() => {
  ensureSerialBridge();
  createWindow();
});

app.on('before-quit', () => {
  // 先标记要退出，防止新的写入
  if (rttBridge) {
    rttBridge.killed = true;
  }
  if (serialBridge) {
    serialBridge.killed = true;
  }
  if (logicProcess) {
    try { logicProcess.kill(); } catch (_e) {}
  }

  // 发送退出命令
  if (rttBridge && rttBridge.stdin && rttBridge.stdin.writable) {
    try {
      rttBridge.stdin.write('EXIT\n', 'utf8');
    } catch (_error) {
    }
  }

  if (serialBridge && serialBridge.stdin && serialBridge.stdin.writable) {
    try {
      serialBridge.stdin.write(`${JSON.stringify({ id: 'quit', cmd: 'close-all' })}\n`);
      serialBridge.stdin.write(`${JSON.stringify({ id: 'quit', cmd: 'exit' })}\n`);
    } catch (_error) {
    }
  }

  // 给进程一点时间退出
  setTimeout(() => {
    if (rttBridge) {
      try { rttBridge.kill(); } catch (_e) {}
    }
    if (serialBridge) {
      try { serialBridge.kill(); } catch (_e) {}
    }
    if (logicProcess) {
      try { logicProcess.kill(); } catch (_e) {}
    }
  }, 100);
});

app.on('window-all-closed', () => {
  app.quit();
});

app.on('activate', () => {
  if (BrowserWindow.getAllWindows().length === 0) {
    createWindow();
  }
});
