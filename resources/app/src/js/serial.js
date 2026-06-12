// ====== 串口操作（原生桌面后端） ======
function initSerialBridge() {
  ipcRenderer.on('serial-event', (_event, message) => {
    const payload = message.payload || {};
    const portId = payload.portId;
    if (message.eventName === 'data') {
      handleReceivedData(portId, base64ToUint8Array(payload.data || ''));
    } else if (message.eventName === 'closed') {
      const inst = _serialInstances.get(portId);
      if (inst) {
        inst.isConnected = false;
        inst.port = null;
        if (_currentSerialId === portId) {
          updateSerialUI(inst);
        }
      }
    } else if (message.eventName === 'error') {
      if (portId && _currentSerialId === portId) {
        appendToDisplay('RX', `[ERROR] ${payload.message || '串口错误'}`, true);
      }
    }
  });

  ipcRenderer.on('rtt-event', (_event, message) => {
    console.log('[RTT] 收到事件:', message.eventName, message.payload);
    const payload = message.payload || {};
    if (message.eventName === 'data') {
      handleRttData(base64ToUint8Array(payload.data || ''), payload.channel ?? 0);
    } else if (message.eventName === 'status') {
      $('rttStatus').textContent = payload.message || '';
      $('rttStatusToolbar').textContent = payload.message || '';
    } else if (message.eventName === 'error') {
      $('rttStatus').textContent = payload.message || 'RTT错误';
      $('rttStatusToolbar').textContent = payload.message || 'RTT错误';
      $('rttStatusDot').classList.remove('connected');
      appendRttLineToAllChannels(`[ERROR] ${payload.message || 'RTT错误'}`, 'error');
    } else if (message.eventName === 'channels') {
      // 自动检测到活跃通道，更新UI
      const detectedChannels = payload.channels || [];
      if (detectedChannels.length > 0) {
        // 更新左侧通道选中状态：只激活ALL，不激活单个通道
        document.querySelectorAll('.ch-tag:not(.ch-tag-all)').forEach(tag => {
          tag.classList.remove('active');
        });
        const allTag = document.querySelector('.ch-tag-all');
        if (allTag && detectedChannels.length > 1) {
          allTag.classList.add('active');
        }
        // 重建通道tab
        buildRttChannelTabs(detectedChannels);
        appendRttLineToAllChannels(`自动检测到 ${detectedChannels.length} 个RTT通道: ${detectedChannels.map(c => 'CH' + c).join(', ')}`, 'status');
      }
    } else if (message.eventName === 'closed') {
      $('rttStatus').textContent = '已断开';
      $('rttStatusToolbar').textContent = '已断开';
      $('rttStatusDot').classList.remove('connected');
      appendRttLineToAllChannels('[RTT已断开]', 'status');
      setRttState(false);
      _freertosMode = false; // 重置FreeRTOS模式
      closeCurrentRun(_freertosData.lastTimestamp || _sysviewTimestamp);
      _freertosData.connected = false;
      // 同步更新FreeRTOS页面状态
      $('freertosStatus').textContent = '已断开';
      $('btnFreertosConnect').textContent = '连接J-Link';
      $('btnFreertosConnect').className = 'btn-primary';
      scheduleFreertosRender();
    }
  });
}

async function refreshPorts() {
  try {
    const result = await ipcRenderer.invoke('serial-list');
    state.availablePorts = result.ports || [];
    renderPortList();
  } catch (err) {
    alert(`${i18n.t('portError')}: ${err.message}`);
  }
}

function renderPortList() {
  const select = $('portSelect');
  const previous = select.value;
  select.innerHTML = `<option value="">${i18n.t('selectPort')}</option>`;

  state.availablePorts.forEach(port => {
    const option = document.createElement('option');
    option.value = port.path;
    option.textContent = getPortDisplayName(port);
    select.appendChild(option);
  });

  const inst = getCurrentSerial();
  if (previous && state.availablePorts.some(port => port.path === previous)) {
    select.value = previous;
  } else if (inst && inst.port && state.availablePorts.some(port => port.path === inst.port.path)) {
    select.value = inst.port.path;
  } else if (state.availablePorts.length > 0) {
    select.value = state.availablePorts[0].path;
  }

  if (inst) {
    inst.port = state.availablePorts.find(port => port.path === select.value) || null;
  }
}

function getPortDisplayName(port) {
  return port.displayName || port.description || port.path;
}

// ====== 串口实例管理 ======
function addSerialInstance() {
  // 找到最小可用ID
  let id = 1;
  while (_serialInstances.has(String(id))) id++;
  const idStr = String(id);
  const inst = new SerialInstance(idStr);
  _serialInstances.set(idStr, inst);

  // 创建tab
  const tabsContainer = $('serialTabs');
  const tab = document.createElement('button');
  tab.className = 'serial-tab';
  tab.dataset.id = idStr;
  tab.innerHTML = `<span class="tab-name">${inst.name}</span><span class="close-btn">×</span>`;
  tab.addEventListener('click', (e) => {
    if (e.target.classList.contains('close-btn')) {
      removeSerialInstance(idStr);
    } else {
      switchSerialInstance(idStr);
    }
  });
  tabsContainer.appendChild(tab);

  // 切换到新创建的实例
  switchSerialInstance(idStr);
}

function switchSerialInstance(id) {
  if (!_serialInstances.has(id)) return;
  _currentSerialId = id;

  // 更新tab样式
  document.querySelectorAll('.serial-tab').forEach(tab => {
    tab.classList.toggle('active', tab.dataset.id === id);
  });

  // 更新显示区域
  const inst = _serialInstances.get(id);
  // 恢复该串口自己的port选择状态
  if (inst.port) {
    $('portSelect').value = inst.port.path;
  } else {
    $('portSelect').value = '';
  }
  updateSerialUI(inst);
  renderDisplayRecords();
}

function removeSerialInstance(id) {
  const inst = _serialInstances.get(id);
  if (!inst) return;

  // 如果已连接，先关闭
  if (inst.isConnected) {
    closePortById(id);
  }

  _serialInstances.delete(id);

  // 移除tab
  const tab = document.querySelector(`.serial-tab[data-id="${id}"]`);
  if (tab) tab.remove();

  // 如果删除的是当前实例，切换到另一个
  if (_currentSerialId === id) {
    const remaining = Array.from(_serialInstances.keys());
    if (remaining.length > 0) {
      switchSerialInstance(remaining[0]);
    } else {
      _currentSerialId = null;
      updateSerialUI(null);
    }
  }
}

function updateSerialUI(inst) {
  if (inst) {
    $('btnConnect').textContent = inst.isConnected ? i18n.t('closePort') : i18n.t('openPort');
    $('btnConnect').classList.toggle('connected', inst.isConnected);
    document.querySelector('.status-dot').classList.toggle('connected', inst.isConnected);
    $('statusText').textContent = inst.isConnected ? i18n.t('connected') : i18n.t('disconnected');
    $('portInfo').textContent = inst.port ? getPortDisplayName(inst.port) : '未选择设备';
    $('serialStatusText').textContent = inst.port ? `${getPortDisplayName(inst.port)} - ${inst.isConnected ? '已连接' : '未连接'}` : '未选择串口';
    const configInputs = [$('portSelect'), $('baudRate'), $('customBaudRate'), $('dataBits'), $('stopBits'), $('parity'), $('flowControl')];
    configInputs.forEach(el => el.disabled = inst.isConnected);
    // 恢复端口选择
    if (inst.port) {
      $('portSelect').value = inst.port.path;
    }
    // 更新tab名称：串口几 (COM几)
    const tab = document.querySelector(`.serial-tab[data-id="${inst.id}"]`);
    if (tab) {
      const nameSpan = tab.querySelector('.tab-name');
      if (nameSpan) {
        const portName = inst.port ? inst.port.path : '';
        nameSpan.textContent = portName ? `串口${inst.id} (${portName})` : `串口${inst.id}`;
      }
    }
  } else {
    $('btnConnect').textContent = i18n.t('openPort');
    $('btnConnect').classList.remove('connected');
    document.querySelector('.status-dot').classList.remove('connected');
    $('statusText').textContent = i18n.t('disconnected');
    $('portInfo').textContent = '未选择设备';
    $('serialStatusText').textContent = '未选择串口';
  }
}

async function toggleConnection() {
  const inst = getCurrentSerial();
  if (!inst) return;
  if (inst.isConnected) {
    await closePort();
  } else {
    await openPort();
  }
}

async function openPort() {
  const inst = getCurrentSerial();
  if (!inst) return;

  try {
    if (!inst.port) {
      inst.port = state.availablePorts.find(port => port.path === $('portSelect').value) || null;
    }

    if (!inst.port) {
      alert(i18n.t('noPort'));
      return;
    }

    let baudRate = parseInt($('baudRate').value);
    if (isNaN(baudRate)) {
      baudRate = parseInt($('customBaudRate').value);
      if (isNaN(baudRate)) { alert('Invalid baud rate'); return; }
    }
    const result = await ipcRenderer.invoke('serial-open', inst.id, {
      path: inst.port.path,
      baudRate,
      dataBits: parseInt($('dataBits').value),
      stopBits: parseInt($('stopBits').value),
      parity: $('parity').value,
      flowControl: $('flowControl').value
    });
    inst.port = result.port || inst.port;
    inst.isConnected = true;
    updateSerialUI(inst);
  } catch (err) {
    alert(`${i18n.t('portError')}: ${err.message}`);
  }
}

async function closePort() {
  const inst = getCurrentSerial();
  if (!inst) return;
  await closePortById(inst.id);
}

async function closePortById(portId) {
  const inst = _serialInstances.get(portId);
  if (!inst) return;

  try {
    if (inst.timedSendInterval) {
      clearInterval(inst.timedSendInterval);
      inst.timedSendInterval = null;
    }
    await ipcRenderer.invoke('serial-close', portId);
  } catch (err) {
    console.error('Close error:', err);
  } finally {
    inst.port = null;
    inst.isConnected = false;
    if (_currentSerialId === portId) {
      updateSerialUI(inst);
    }
  }
}

// ====== 数据收发 ======
function handleReceivedData(portId, data) {
  const inst = _serialInstances.get(portId);
  if (!inst) return;

  inst.rxBytes += data.length;
  if (_currentSerialId === portId) {
    updateByteCount();
  }
  const bytes = new Uint8Array(data);

  // 处理UTF-8多字节字符截断问题
  let combined;
  if (inst.utf8Pending && inst.utf8Pending.length > 0) {
    combined = new Uint8Array(inst.utf8Pending.length + bytes.length);
    combined.set(inst.utf8Pending, 0);
    combined.set(bytes, inst.utf8Pending.length);
  } else {
    combined = bytes;
  }

  // 找出尾部不完整的UTF-8序列并缓存
  const incompleteStart = findUtf8IncompleteStart(combined);
  let completeData, newPending;
  if (incompleteStart >= 0 && incompleteStart < combined.length) {
    completeData = combined.slice(0, incompleteStart);
    newPending = combined.slice(incompleteStart);
  } else {
    completeData = combined;
    newPending = null;
  }
  inst.utf8Pending = newPending;

  inst.receivedDataBuffer.push(completeData);
  inst.displayRecords.push({ direction: 'RX', data: Array.from(completeData), time: Date.now() });

  if (_currentSerialId === portId) {
    renderDisplayRecords();
  }
  parseProtocol(completeData);
}

// 从字节数组末尾查找不完整的UTF-8序列起始位置
// 返回不完整部分的起始索引，如果没有不完整序列返回-1
function findUtf8IncompleteStart(bytes) {
  if (bytes.length === 0) return -1;
  // 从末尾往前找，确定最后一个UTF-8字符的起始字节
  let i = bytes.length - 1;
  // 跳过所有连续字节(10xxxxxx)
  while (i >= 0 && (bytes[i] & 0xC0) === 0x80) i--;
  if (i < 0) return 0; // 全是连续字节，都不完整
  const lead = bytes[i];
  if ((lead & 0x80) === 0x00) {
    // ASCII单字节，完整
    return -1;
  }
  // 计算这个多字节字符应该有多少字节
  let expectedLen = 0;
  if ((lead & 0xE0) === 0xC0) expectedLen = 2;
  else if ((lead & 0xF0) === 0xE0) expectedLen = 3;
  else if ((lead & 0xF8) === 0xF0) expectedLen = 4;
  else return -1; // 非法前导字节，当作完整处理
  const actualLen = bytes.length - i;
  if (actualLen < expectedLen) {
    return i; // 不完整，从i开始的部分需要缓存
  }
  return -1; // 完整
}

async function sendData() {
  const inst = getCurrentSerial();
  if (!inst || !inst.isConnected) { alert(i18n.t('noPort')); return; }
  let data = $('txInput').value;
  if (!data) return;
  const isHex = $('txHexMode').checked;
  if (isHex) {
    const hexStr = data.replace(/[^0-9a-fA-F]/g, '');
    if (hexStr.length % 2 !== 0) { alert(i18n.t('invalidHex')); return; }
  }
  if ($('txNewline').checked && !isHex) data += '\r\n';
  try {
    let buffer;
    if (isHex) {
      const hexStr = data.replace(/[^0-9a-fA-F]/g, '');
      buffer = hexToUint8Array(hexStr);
    } else {
      buffer = new TextEncoder().encode(data);
    }
    await writeSerial(buffer);
    inst.txBytes += buffer.length;
    updateByteCount();
    appendToDisplay('TX', buffer);
    addToHistory(data, isHex);
  } catch (err) {
    appendToDisplay('TX', `[ERROR] ${err.message}`, true);
  }
}

function appendToDisplay(direction, data, isError = false) {
  const inst = getCurrentSerial();
  if (!inst) return;

  if (!isError) {
    const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
    inst.displayRecords.push({ direction, data: Array.from(bytes), time: Date.now() });
    renderDisplayRecords();
    return;
  }

  inst.displayRecords.push({ direction, text: String(data), isError: true, time: Date.now() });
  renderDisplayRecords();
}

function renderDisplayRecords() {
  const container = $('rxDisplay');
  container.innerHTML = '';

  const inst = getCurrentSerial();
  if (!inst) return;

  if ($('rxHexMode').checked) {
    inst.displayRecords.forEach(record => {
      addDisplayLine(record.direction, record.isError ? record.text : uint8ToHex(record.data), record.time, record.isError);
    });
  } else {
    let pending = null;
    inst.displayRecords.forEach(record => {
      if (record.isError) {
        flushPending();
        addDisplayLine(record.direction, record.text, record.time, true);
        return;
      }

      const text = decodeBytes(record.data);
      if (!pending || pending.direction !== record.direction) {
        flushPending();
        pending = { direction: record.direction, text: '', time: record.time };
      }

      pending.text += text;
      const parts = pending.text.split(/\r?\n/);
      for (let index = 0; index < parts.length - 1; index++) {
        addDisplayLine(pending.direction, parts[index], pending.time, false);
        pending.time = record.time;
      }
      pending.text = parts[parts.length - 1];
    });
    flushPending();

    function flushPending() {
      if (pending && pending.text.length > 0) {
        addDisplayLine(pending.direction, pending.text, pending.time, false);
      }
      pending = null;
    }
  }

  if ($('autoScroll').checked) container.scrollTop = container.scrollHeight;
  while (container.children.length > 5000) container.removeChild(container.firstChild);
}

function addDisplayLine(direction, text, time, isError = false) {
  const container = $('rxDisplay');
  const line = document.createElement('div');
  line.className = direction === 'RX' ? 'rx-line' : 'tx-line';
  if ($('rxTimestamp').checked) {
    const ts = document.createElement('span');
    ts.className = 'timestamp';
    ts.textContent = formatTimestamp(new Date(time || Date.now()));
    line.appendChild(ts);
  }
  const dir = document.createElement('span');
  dir.className = 'direction';
  // 不显示方向箭头
  line.appendChild(dir);
  const content = document.createElement('span');
  content.textContent = text;
  if (isError) content.style.color = 'var(--danger)';
  line.appendChild(content);
  container.appendChild(line);
}

function uint8ToHex(data) {
  return Array.from(new Uint8Array(data)).map(b => b.toString(16).toUpperCase().padStart(2, '0')).join(' ');
}

function hexToUint8Array(hex) {
  const arr = new Uint8Array(hex.length / 2);
  for (let i = 0; i < hex.length; i += 2) arr[i / 2] = parseInt(hex.substr(i, 2), 16);
  return arr;
}

function decodeBytes(data) {
  return new TextDecoder($('textEncoding')?.value || 'utf-8').decode(new Uint8Array(data));
}

function bytesToBase64(data) {
  return Buffer.from(new Uint8Array(data)).toString('base64');
}

function base64ToUint8Array(data) {
  return new Uint8Array(Buffer.from(data, 'base64'));
}

async function writeSerial(data) {
  const inst = getCurrentSerial();
  if (!inst) throw new Error('No serial instance');
  return await ipcRenderer.invoke('serial-write', inst.id, bytesToBase64(data));
}

function updateByteCount() {
  const inst = getCurrentSerial();
  if (inst) {
    $('rxCount').textContent = inst.rxBytes;
    $('txCount').textContent = inst.txBytes;
  } else {
    $('rxCount').textContent = '0';
    $('txCount').textContent = '0';
  }
}

// ====== 定时发送 ======
function startTimedSend() {
  const inst = getCurrentSerial();
  if (!inst || !inst.isConnected) { alert(i18n.t('noPort')); return; }
  const data = $('txInput').value;
  if (!data) return;
  const isHex = $('txHexMode').checked;
  const interval = parseInt($('timedInterval').value) || 1000;
  inst.timedSendInterval = setInterval(async () => {
    if (!inst.isConnected) { stopTimedSend(); return; }
    try {
      let buffer;
      if (isHex) {
        const hexStr = data.replace(/[^0-9a-fA-F]/g, '');
        buffer = hexToUint8Array(hexStr);
      } else {
        buffer = new TextEncoder().encode(data);
      }
      await writeSerial(buffer);
      inst.txBytes += buffer.length;
      updateByteCount();
    } catch (err) { stopTimedSend(); }
  }, interval);
  $('btnStartTimed').disabled = true;
  $('btnStopTimed').disabled = false;
}

function stopTimedSend() {
  const inst = getCurrentSerial();
  if (inst && inst.timedSendInterval) {
    clearInterval(inst.timedSendInterval);
    inst.timedSendInterval = null;
  }
  $('btnStartTimed').disabled = false;
  $('btnStopTimed').disabled = true;
}

// ====== 预设指令 ======
function addPreset() {
  const name = $('presetName').value.trim();
  const value = $('presetValue').value.trim();
  if (!name || !value) return;
  state.presets.push({ name, value });
  savePresets(); renderPresets();
  $('presetName').value = ''; $('presetValue').value = '';
}
function removePreset(index) { state.presets.splice(index, 1); savePresets(); renderPresets(); }
function renderPresets() {
  $('presetList').innerHTML = '';
  state.presets.forEach((p, i) => {
    const item = document.createElement('div');
    item.className = 'preset-item';
    item.innerHTML = `<span class="preset-name">${p.name}</span><span class="preset-val" title="${p.value}">${p.value}</span><button onclick="sendPreset(${i})">▶</button><button onclick="removePreset(${i})">✕</button>`;
    $('presetList').appendChild(item);
  });
}
async function sendPreset(index) {
  const inst = getCurrentSerial();
  if (!inst || !inst.isConnected) { alert(i18n.t('noPort')); return; }
  const preset = state.presets[index];
  const isHex = $('txHexMode').checked;
  try {
    let buffer = isHex ? hexToUint8Array(preset.value.replace(/[^0-9a-fA-F]/g, '')) : new TextEncoder().encode(preset.value);
    await writeSerial(buffer);
    inst.txBytes += buffer.length;
    updateByteCount();
    appendToDisplay('TX', buffer);
  } catch (err) { appendToDisplay('TX', `[ERROR] ${err.message}`, true); }
}
function savePresets() { localStorage.setItem('serialPresets', JSON.stringify(state.presets)); }
function loadPresets() {
  try { const s = localStorage.getItem('serialPresets'); if (s) { state.presets = JSON.parse(s); renderPresets(); } } catch(e) {}
}

// ====== 发送历史 ======
function addToHistory(data, isHex) {
  state.sendHistory.unshift({ data, isHex, time: Date.now() });
  if (state.sendHistory.length > 50) state.sendHistory.pop();
  updateHistorySelect();
}
function updateHistorySelect() {
  $('historySelect').innerHTML = `<option value="">${i18n.t('selectHistory')}</option>`;
  state.sendHistory.forEach(entry => {
    const option = document.createElement('option');
    option.value = entry.data;
    option.textContent = `${entry.isHex ? '[HEX] ' : ''}${entry.data.substring(0, 50)}`;
    $('historySelect').appendChild(option);
  });
}

// ====== 清空/保存 ======
function clearReceive() {
  const inst = getCurrentSerial();
  if (inst) {
    inst.rxBytes = 0;
    inst.txBytes = 0;
    inst.receivedDataBuffer = [];
    inst.displayRecords = [];
    inst.utf8Pending = null;
  }
  $('rxDisplay').innerHTML = '';
  updateByteCount();
}
async function saveReceivedData() {
  const inst = getCurrentSerial();
  if (!inst) return;
  const allData = concatUint8Arrays(inst.receivedDataBuffer);
  const isHex = $('rxHexMode').checked;
  const content = isHex ? uint8ToHex(allData) : decodeBytes(allData);
  const blob = new Blob([content], { type: 'text/plain' });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url; a.download = `serial_data_${Date.now()}.txt`;
  a.click(); URL.revokeObjectURL(url);
  appendToDisplay('RX', `[${i18n.t('dataSaved')}]`, true);
}

function concatUint8Arrays(arrays) {
  let totalLen = arrays.reduce((sum, a) => sum + a.length, 0);
  const result = new Uint8Array(totalLen);
  let offset = 0;
  arrays.forEach(a => { result.set(a, offset); offset += a.length; });
  return result;
}

// ====== 文件发送 ======
function sendFile() {
  const inst = getCurrentSerial();
  if (!inst || !inst.isConnected) { alert(i18n.t('noPort')); return; }
  $('fileInput').click();
}
async function handleFileSelect(e) {
  const inst = getCurrentSerial();
  if (!inst) return;
  const file = e.target.files[0];
  if (!file) return;
  try {
    const buffer = await file.arrayBuffer();
    const data = new Uint8Array(buffer);
    const chunkSize = 4096;
    for (let offset = 0; offset < data.length; offset += chunkSize) {
      const chunk = data.slice(offset, Math.min(offset + chunkSize, data.length));
      await writeSerial(chunk);
      await new Promise(r => setTimeout(r, 50));
    }
    inst.txBytes += data.length;
    updateByteCount();
    appendToDisplay('TX', `[${i18n.t('fileSent')}: ${data.length} bytes]`, true);
  } catch (err) {
    appendToDisplay('TX', `[${i18n.t('fileSendFail')}: ${err.message}]`, true);
  }
  $('fileInput').value = '';
}

