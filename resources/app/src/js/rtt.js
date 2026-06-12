// ====== RTT打印 ======
let _rttConnected = false;
let _rttActiveChannel = 'all'; // 'all' 或通道号
const _rttChannelData = {}; // { channel: { pending: '', records: [], paused: false } }
const _rttPausedChannels = new Set(); // 暂停的通道集合

function getRttChannelState(ch) {
  if (!_rttChannelData[ch]) _rttChannelData[ch] = { pending: '', records: [], paused: false };
  return _rttChannelData[ch];
}

function getSelectedChannels() {
  const allTag = document.querySelector('.ch-tag-all');
  const isAllSelected = allTag && allTag.classList.contains('active');
  if (isAllSelected) {
    return 'all'; // 特殊标记：ALL模式，后端自动探测
  }
  return Array.from(document.querySelectorAll('.ch-tag:not(.ch-tag-all).active')).map(el => parseInt(el.dataset.ch)).filter(n => !isNaN(n));
}

function buildRttChannelTabs(channels) {
  const tabsEl = $('rttChannelTabs');
  const displaysEl = $('rttChannelDisplays');

  // 先把已有的display元素暂存起来，避免被innerHTML清空
  const existingDisplays = {};
  displaysEl.querySelectorAll('.rtt-ch-display').forEach(d => {
    existingDisplays[d.id] = d;
    d.remove();
  });

  tabsEl.innerHTML = '';
  tabsEl.style.display = ''; // 始终显示tab栏

  // ALL tab（仅多通道时显示）
  if (channels.length > 1) {
    const allTab = document.createElement('button');
    allTab.className = 'tab active';
    allTab.innerHTML = 'AUTO';
    allTab.dataset.channel = 'all';
    allTab.addEventListener('click', () => {
      tabsEl.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
      allTab.classList.add('active');
      _rttActiveChannel = 'all';
      displaysEl.querySelectorAll('.rtt-ch-display').forEach(d => d.style.display = 'none');
      const target = $('rttChDisplayAll');
      if (target) target.style.display = '';
    });
    tabsEl.appendChild(allTab);

    // ALL display
    const allDisplayId = 'rttChDisplayAll';
    if (existingDisplays[allDisplayId]) {
      displaysEl.appendChild(existingDisplays[allDisplayId]);
      existingDisplays[allDisplayId].style.display = '';
    } else {
      const display = document.createElement('div');
      display.className = 'display-area rtt-ch-display';
      display.id = allDisplayId;
      displaysEl.appendChild(display);
    }
  }

  channels.forEach((ch, i) => {
    const isSingleChannel = channels.length === 1;
    const tab = document.createElement('button');
    tab.className = 'tab' + (isSingleChannel && i === 0 ? ' active' : '');
    tab.dataset.channel = ch;

    const tabLabel = document.createElement('span');
    tabLabel.textContent = 'CH' + ch;
    tab.appendChild(tabLabel);

    // 暂停图标
    const pauseBtn = document.createElement('span');
    pauseBtn.className = 'ch-pause-btn';
    pauseBtn.textContent = _rttPausedChannels.has(ch) ? '▶' : '⏸';
    pauseBtn.title = _rttPausedChannels.has(ch) ? '恢复此通道' : '暂停此通道';
    pauseBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      toggleChannelPause(ch);
    });
    tab.appendChild(pauseBtn);

    tab.addEventListener('click', (e) => {
      if (e.target.classList.contains('ch-pause-btn')) return;
      tabsEl.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
      tab.classList.add('active');
      _rttActiveChannel = ch;
      displaysEl.querySelectorAll('.rtt-ch-display').forEach(d => d.style.display = 'none');
      const target = $('rttChDisplay' + ch);
      if (target) target.style.display = '';
    });
    tabsEl.appendChild(tab);

    const displayId = 'rttChDisplay' + ch;
    if (existingDisplays[displayId]) {
      displaysEl.appendChild(existingDisplays[displayId]);
      existingDisplays[displayId].style.display = isSingleChannel ? '' : 'none';
    } else {
      const display = document.createElement('div');
      display.className = 'display-area rtt-ch-display';
      display.id = displayId;
      display.style.display = isSingleChannel ? '' : 'none';
      displaysEl.appendChild(display);
    }
  });

  _rttActiveChannel = channels.length > 1 ? 'all' : channels[0];
}

function toggleChannelPause(ch) {
  const chState = getRttChannelState(ch);
  chState.paused = !chState.paused;
  if (chState.paused) {
    _rttPausedChannels.add(ch);
  } else {
    _rttPausedChannels.delete(ch);
  }
  // 更新tab上的图标和样式
  const tab = document.querySelector(`.tab[data-channel="${ch}"]`);
  const pauseBtn = tab ? tab.querySelector('.ch-pause-btn') : null;
  if (tab) tab.classList.toggle('paused-channel', chState.paused);
  if (pauseBtn) {
    pauseBtn.textContent = chState.paused ? '▶' : '⏸';
    pauseBtn.title = chState.paused ? '恢复此通道' : '暂停此通道';
  }
}

function toggleRtt() {
  if (_rttConnected) {
    stopRtt();
  } else {
    startRtt();
  }
}

function startRtt() {
  const channels = getSelectedChannels();
  const isAllMode = channels === 'all';
  if (!isAllMode && channels.length === 0) {
    alert('请至少选择一个RTT通道');
    return;
  }

  const config = {
    dllPath: $('rttDllPath').value.trim(),
    device: $('rttDevice').value.trim(),
    interface: $('rttInterface').value,
    speed: parseInt($('rttSpeed').value) || 4000,
    channels: isAllMode ? [0, 1] : channels, // AUTO模式默认包含通道0和通道1（SystemView）
    autoDetect: isAllMode,
    searchStart: $('rttSearchStart').value.trim(),
    searchSize: $('rttSearchSize').value.trim()
  };

  // ALL模式：先创建一个临时的ALL display用于显示连接状态
  if (isAllMode) {
    const displaysEl = $('rttChannelDisplays');
    const tabsEl = $('rttChannelTabs');
    tabsEl.innerHTML = '';
    tabsEl.style.display = '';
    // 创建ALL tab
    const allTab = document.createElement('button');
    allTab.className = 'tab active';
    allTab.innerHTML = 'AUTO';
    allTab.dataset.channel = 'all';
    tabsEl.appendChild(allTab);
    // 创建ALL display
    let allDisplay = $('rttChDisplayAll');
    if (!allDisplay) {
      allDisplay = document.createElement('div');
      allDisplay.className = 'display-area rtt-ch-display';
      allDisplay.id = 'rttChDisplayAll';
      displaysEl.appendChild(allDisplay);
    }
    // 清空旧display
    displaysEl.querySelectorAll('.rtt-ch-display').forEach(d => {
      if (d.id !== 'rttChDisplayAll') d.remove();
    });
    allDisplay.style.display = '';
    allDisplay.innerHTML = '';
    _rttActiveChannel = 'all';
  } else {
    buildRttChannelTabs(channels);
  }

  $('rttStatus').textContent = '正在连接...';
  $('rttStatusToolbar').textContent = '正在连接...';
  appendRttLineToAllChannels(`正在连接 RTT: ${config.device || '未指定芯片'} / ${config.interface.toUpperCase()} / ${config.speed} kHz`, 'status');
  ipcRenderer.invoke('rtt-start', config).then(() => {
    setRttState(true);
  }).catch(err => {
    $('rttStatus').textContent = '连接失败';
    $('rttStatusToolbar').textContent = '连接失败';
    $('rttStatusDot').classList.remove('connected');
    appendRttLineToAllChannels(`[ERROR] ${err.message}`, 'error');
    setRttState(false);
  });
}

function stopRtt() {
  ipcRenderer.invoke('rtt-stop').finally(() => setRttState(false));
}

function setRttState(connected) {
  _rttConnected = connected;
  const btn = $('btnRttConnect');
  btn.textContent = connected ? '断开RTT' : '连接RTT';
  btn.className = connected ? 'btn-connect btn-stop' : 'btn-connect';
  $('rttStatusDot').classList.toggle('connected', connected);
  ['rttDllPath', 'rttDevice', 'rttInterface', 'rttSpeed', 'rttSearchStart', 'rttSearchSize'].forEach(id => {
    const el = $(id);
    if (el) el.disabled = connected;
  });
  document.querySelectorAll('.ch-tag').forEach(tag => {
    if (connected) tag.classList.add('disabled');
    else tag.classList.remove('disabled');
  });
}

let _freertosMode = false; // 标记是否从FreeRTOS页面连接
let _freertosSysviewChannel = 1;

function handleRttData(data, channel) {
  // 如果是从FreeRTOS页面连接，指定通道用于SystemView数据
  if (_freertosMode && channel === _freertosSysviewChannel) {
    handleSysviewData(data);
    return;
  }

  const chState = getRttChannelState(channel);
  chState.records.push({ data: Array.from(data), time: Date.now() });

  // 如果该通道未暂停，写入该通道的display和ALL display
  if (!chState.paused) {
    const text = decodeRttBytes(data);
    appendRttDataToChannel(channel, text);
    // 同时写入ALL display
    appendRttDataToAll(channel, text);
  }
}

function appendRttDataToChannel(channel, text) {
  const chState = getRttChannelState(channel);
  chState.pending += text;
  const parts = chState.pending.split(/\r?\n/);
  for (let i = 0; i < parts.length - 1; i++) {
    appendRttLineToChannel(channel, parts[i], 'data');
  }
  chState.pending = parts[parts.length - 1];
  if (chState.pending.length > 0) {
    appendRttLineToChannel(channel, chState.pending, 'data');
    chState.pending = '';
  }
}

function appendRttLineToChannel(channel, text, kind = 'data') {
  const container = $('rttChDisplay' + channel);
  if (!container) return;
  const line = document.createElement('div');
  line.className = kind === 'error' ? 'tx-line' : 'rx-line';
  if ($('rttTimestamp').checked) {
    const ts = document.createElement('span');
    ts.className = 'timestamp';
    ts.textContent = formatTimestamp();
    line.appendChild(ts);
  }
  const content = document.createElement('span');
  content.textContent = text;
  if (kind === 'error') content.style.color = 'var(--danger)';
  if (kind === 'status') content.style.color = 'var(--text-secondary)';
  line.appendChild(content);
  container.appendChild(line);
  while (container.children.length > 5000) container.removeChild(container.firstChild);
  if (channel === _rttActiveChannel && $('rttAutoScroll').checked) {
    container.scrollTop = container.scrollHeight;
  }
}

// ALL通道：带[CHx]前缀
let _rttAllPending = '';
function appendRttDataToAll(channel, text) {
  const allContainer = $('rttChDisplayAll');
  if (!allContainer) return;

  _rttAllPending += text;
  const parts = _rttAllPending.split(/\r?\n/);
  for (let i = 0; i < parts.length - 1; i++) {
    appendRttLineToAll(channel, parts[i], 'data');
  }
  _rttAllPending = parts[parts.length - 1];
  if (_rttAllPending.length > 0) {
    appendRttLineToAll(channel, _rttAllPending, 'data');
    _rttAllPending = '';
  }
}

function appendRttLineToAll(channel, text, kind = 'data') {
  const container = $('rttChDisplayAll');
  if (!container) return;
  const line = document.createElement('div');
  line.className = kind === 'error' ? 'tx-line' : 'rx-line';
  if ($('rttTimestamp').checked) {
    const ts = document.createElement('span');
    ts.className = 'timestamp';
    ts.textContent = formatTimestamp();
    line.appendChild(ts);
  }
  const chTag = document.createElement('span');
  chTag.className = 'ch-label';
  chTag.textContent = `[CH${channel}] `;
  chTag.style.color = 'var(--accent)';
  chTag.style.fontWeight = '600';
  chTag.style.marginRight = '4px';
  line.appendChild(chTag);
  const content = document.createElement('span');
  content.textContent = text;
  if (kind === 'error') content.style.color = 'var(--danger)';
  if (kind === 'status') content.style.color = 'var(--text-secondary)';
  line.appendChild(content);
  container.appendChild(line);
  while (container.children.length > 5000) container.removeChild(container.firstChild);
  if (_rttActiveChannel === 'all' && $('rttAutoScroll').checked) {
    container.scrollTop = container.scrollHeight;
  }
}

function appendRttLineToAllChannels(text, kind = 'data') {
  // 写入ALL display
  const allContainer = $('rttChDisplayAll');
  if (allContainer) {
    const line = document.createElement('div');
    line.className = kind === 'error' ? 'tx-line' : 'rx-line';
    if ($('rttTimestamp').checked) {
      const ts = document.createElement('span');
      ts.className = 'timestamp';
      ts.textContent = formatTimestamp();
      line.appendChild(ts);
    }
    const content = document.createElement('span');
    content.textContent = text;
    if (kind === 'error') content.style.color = 'var(--danger)';
    if (kind === 'status') content.style.color = 'var(--text-secondary)';
    line.appendChild(content);
    allContainer.appendChild(line);
  }
}

function renderRttRecords() {
  Object.keys(_rttChannelData).forEach(ch => {
    const container = $('rttChDisplay' + ch);
    if (!container) return;
    container.innerHTML = '';
    const chState = _rttChannelData[ch];
    chState.pending = '';
    let pending = '';
    chState.records.forEach(record => {
      const text = decodeRttBytes(record.data);
      pending += text;
      const parts = pending.split(/\r?\n/);
      for (let i = 0; i < parts.length - 1; i++) {
        appendRttLineToChannel(parseInt(ch), parts[i], 'data');
      }
      pending = parts[parts.length - 1];
    });
    if (pending.length > 0) {
      appendRttLineToChannel(parseInt(ch), pending, 'data');
    }
  });

  // 重新渲染ALL display
  const allContainer = $('rttChDisplayAll');
  if (allContainer) {
    allContainer.innerHTML = '';
    _rttAllPending = '';
    // 收集所有通道的records，按时间排序
    const allRecords = [];
    Object.keys(_rttChannelData).forEach(ch => {
      const chNum = parseInt(ch);
      _rttChannelData[ch].records.forEach(record => {
        allRecords.push({ ...record, channel: chNum });
      });
    });
    allRecords.sort((a, b) => a.time - b.time);
    let pending = '';
    let lastCh = -1;
    allRecords.forEach(record => {
      const text = decodeRttBytes(record.data);
      pending += text;
      const parts = pending.split(/\r?\n/);
      for (let i = 0; i < parts.length - 1; i++) {
        if (record.channel !== lastCh) {
          appendRttLineToAll(record.channel, parts[i], 'data');
          lastCh = record.channel;
        } else {
          appendRttLineToAll(record.channel, parts[i], 'data');
        }
      }
      pending = parts[parts.length - 1];
    });
    if (pending.length > 0 && allRecords.length > 0) {
      appendRttLineToAll(allRecords[allRecords.length - 1].channel, pending, 'data');
    }
  }
}

function decodeRttBytes(data) {
  return new TextDecoder($('rttEncoding')?.value || 'utf-8').decode(new Uint8Array(data));
}

