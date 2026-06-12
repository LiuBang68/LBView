// ====== 全局状态 ======
// 串口实例管理
const { ipcRenderer } = require('electron');

let _serialInstances = new Map(); // portId -> SerialInstance
let _currentSerialId = null;
let _serialIdCounter = 0;

// 单个串口实例的状态
class SerialInstance {
  constructor(id) {
    this.id = id;
    this.name = `串口 ${id}`;
    this.port = null;
    this.isConnected = false;
    this.rxBytes = 0;
    this.txBytes = 0;
    this.rxRate = 0;
    this.txRate = 0;
    this.rxRatePrev = 0;
    this.txRatePrev = 0;
    this.receivedDataBuffer = [];
    this.displayRecords = [];
    this.utf8Pending = null;
    this.timedSendInterval = null;
    this.protocolBuffer = new Uint8Array(0);
  }
}

// 全局状态（非串口相关）
const state = {
  availablePorts: [],
  sendHistory: [],
  presets: [],
  rttRecords: [],
  protocolConfig: {
    format: 'custom',
    frameHeader: [0xAA, 0x55],
    frameTail: [0x55, 0xAA],
    lengthPos: 2,
    lengthBytes: 1,
    crcCheck: 'crc16'
  }
};

// 获取当前串口实例
function getCurrentSerial() {
  return _currentSerialId ? _serialInstances.get(_currentSerialId) : null;
}

const $ = id => document.getElementById(id);

function formatTimestamp(d) {
  const t = d || new Date();
  return String(t.getHours()).padStart(2,'0') + ':' + String(t.getMinutes()).padStart(2,'0') + ':' + String(t.getSeconds()).padStart(2,'0') + '.' + String(t.getMilliseconds()).padStart(3,'0');
}

// ====== 可搜索下拉框 ======
function initSearchSelect(containerId, options) {
  const container = document.getElementById(containerId);
  if (!container) return;
  const input = container.querySelector('.search-select-input');
  const dropdown = container.querySelector('.search-select-dropdown');

  options.forEach(opt => {
    const div = document.createElement('div');
    div.className = 'search-select-option';
    div.textContent = opt;
    div.addEventListener('mousedown', e => {
      e.preventDefault();
      input.value = opt;
      dropdown.classList.remove('show');
    });
    dropdown.appendChild(div);
  });

  input.addEventListener('focus', () => {
    if (input.disabled) return;
    filterSearchOptions(input, dropdown);
    dropdown.classList.add('show');
  });

  input.addEventListener('input', () => {
    filterSearchOptions(input, dropdown);
  });

  input.addEventListener('blur', () => {
    dropdown.classList.remove('show');
  });

  input.addEventListener('keydown', e => {
    if (e.key === 'Escape') {
      dropdown.classList.remove('show');
      input.blur();
    }
  });
}

function filterSearchOptions(input, dropdown) {
  const val = input.value.toLowerCase();
  let hasVisible = false;
  dropdown.querySelectorAll('.search-select-option').forEach(opt => {
    const match = opt.textContent.toLowerCase().includes(val);
    opt.classList.toggle('hidden', !match);
    if (match) hasVisible = true;
  });
  dropdown.classList.toggle('show', hasVisible || val === '');
}

function clampNumber(value, min, max) {
  return Math.max(min, Math.min(max, value));
}

function initResizableLayout() {
  initSidebarResize();
  initSendAreaResize();
  initFreertosPanelResize();
  initLogicPanelResize();
  initLogicChannelResize();
}

function initSidebarResize() {
  const panel = document.querySelector('.config-panel');
  const handle = $('appSidebarResizer');
  if (!panel || !handle) return;

  const savedWidth = parseInt(localStorage.getItem('lbview.sidebarWidth'), 10);
  if (Number.isFinite(savedWidth)) {
    panel.style.width = `${clampNumber(savedWidth, 180, 560)}px`;
    panel.style.minWidth = panel.style.width;
  }

  let drag = null;
  handle.addEventListener('mousedown', e => {
    drag = { startX: e.clientX, startWidth: panel.getBoundingClientRect().width };
    handle.classList.add('dragging');
    document.body.style.cursor = 'col-resize';
    e.preventDefault();
  });

  window.addEventListener('mousemove', e => {
    if (!drag) return;
    const width = clampNumber(drag.startWidth + e.clientX - drag.startX, 180, 560);
    panel.style.width = `${width}px`;
    panel.style.minWidth = `${width}px`;
    scheduleFreertosRender();
    if (typeof resizeLogicCanvas === 'function') resizeLogicCanvas();
  });

  window.addEventListener('mouseup', () => {
    if (!drag) return;
    localStorage.setItem('lbview.sidebarWidth', String(Math.round(panel.getBoundingClientRect().width)));
    handle.classList.remove('dragging');
    document.body.style.cursor = '';
    drag = null;
  });
}

function getFreertosPanelHeights(container) {
  return Array.from(container.querySelectorAll(':scope > .sv-panel')).map(panel => Math.max(70, panel.getBoundingClientRect().height));
}

function normalizeFreertosPanelHeights(container, heights) {
  const source = heights.length === 4 ? heights.slice() : getFreertosPanelHeights(container);
  const minHeights = [90, 80, 80, 110];
  const contentHeight = Math.max(1, container.clientHeight - 12 - 6 * 6 - 6 * 3);
  const totalTarget = Math.max(minHeights.reduce((sum, value) => sum + value, 0), contentHeight);
  const currentTotal = Math.max(1, source.reduce((sum, value) => sum + value, 0));
  let next = source.map((value, index) => Math.max(minHeights[index], value / currentTotal * totalTarget));
  let delta = totalTarget - next.reduce((sum, value) => sum + value, 0);
  next[3] += delta;
  if (next[3] < minHeights[3]) {
    let need = minHeights[3] - next[3];
    next[3] = minHeights[3];
    for (let i = 0; i < 3 && need > 0; i++) {
      const take = Math.min(next[i] - minHeights[i], need);
      next[i] -= take;
      need -= take;
    }
  }
  return next;
}

function applyFreertosPanelHeights(container, heights) {
  if (!container || heights.length !== 4) return;
  const next = normalizeFreertosPanelHeights(container, heights);
  container.style.gridTemplateRows = `${next[0]}px 6px ${next[1]}px 6px ${next[2]}px 6px ${next[3]}px`;
  localStorage.setItem('lbview.freertosRows', next.map(v => Math.round(v)).join(','));
  scheduleFreertosRender();
}

function initFreertosPanelResize() {
  const container = document.querySelector('.freertos-container');
  if (!container) return;

  const saved = (localStorage.getItem('lbview.freertosRows') || '')
    .split(',')
    .map(v => parseInt(v, 10))
    .filter(Number.isFinite);
  if (saved.length === 4) {
    requestAnimationFrame(() => applyFreertosPanelHeights(container, saved.map(v => Math.max(70, v))));
  }

  let drag = null;
  container.querySelectorAll('.sv-row-resizer').forEach(handle => {
    handle.addEventListener('mousedown', e => {
      drag = {
        index: parseInt(handle.dataset.svResizer, 10),
        startY: e.clientY,
        heights: getFreertosPanelHeights(container)
      };
      handle.classList.add('dragging');
      document.body.style.cursor = 'row-resize';
      e.preventDefault();
    });
  });

  window.addEventListener('mousemove', e => {
    if (!drag) return;
    const next = drag.heights.slice();
    const delta = e.clientY - drag.startY;
    const a = drag.index;
    const b = a + 1;
    const minA = a === 0 ? 90 : 70;
    const minB = b === 3 ? 110 : 70;
    const usedDelta = clampNumber(delta, minA - next[a], next[b] - minB);
    next[a] += usedDelta;
    next[b] -= usedDelta;
    applyFreertosPanelHeights(container, next);
  });

  window.addEventListener('mouseup', () => {
    if (!drag) return;
    container.querySelectorAll('.sv-row-resizer.dragging').forEach(el => el.classList.remove('dragging'));
    document.body.style.cursor = '';
    drag = null;
  });

  window.addEventListener('resize', () => {
    applyFreertosPanelHeights(container, getFreertosPanelHeights(container));
  });
}

function initLogicPanelResize() {
  const panel = $('logicDecodedPanel');
  const handle = $('logicDecodedResizer');
  if (!panel || !handle) return;

  const savedWidth = parseInt(localStorage.getItem('lbview.logicDecodedWidth'), 10);
  if (Number.isFinite(savedWidth)) {
    panel.style.width = `${clampNumber(savedWidth, 220, 620)}px`;
  }

  let drag = null;
  handle.addEventListener('mousedown', e => {
    drag = { startX: e.clientX, startWidth: panel.getBoundingClientRect().width };
    document.body.style.cursor = 'col-resize';
    e.preventDefault();
  });

  window.addEventListener('mousemove', e => {
    if (!drag) return;
    const width = clampNumber(drag.startWidth - (e.clientX - drag.startX), 220, 620);
    panel.style.width = `${width}px`;
    if (typeof resizeLogicCanvas === 'function') resizeLogicCanvas();
  });

  window.addEventListener('mouseup', () => {
    if (!drag) return;
    localStorage.setItem('lbview.logicDecodedWidth', String(Math.round(panel.getBoundingClientRect().width)));
    document.body.style.cursor = '';
    drag = null;
  });
}

function initSendAreaResize() {
  const sendArea = $('sendArea');
  const handle = $('sendAreaResizer');
  if (!sendArea || !handle) return;

  const savedHeight = parseInt(localStorage.getItem('lbview.sendAreaHeight'), 10);
  if (Number.isFinite(savedHeight)) {
    sendArea.style.height = `${clampNumber(savedHeight, 92, 320)}px`;
  }

  let drag = null;
  handle.addEventListener('mousedown', e => {
    drag = { startY: e.clientY, startHeight: sendArea.getBoundingClientRect().height };
    handle.classList.add('dragging');
    document.body.style.cursor = 'row-resize';
    e.preventDefault();
  });

  window.addEventListener('mousemove', e => {
    if (!drag) return;
    const height = clampNumber(drag.startHeight - (e.clientY - drag.startY), 92, 320);
    sendArea.style.height = `${height}px`;
  });

  window.addEventListener('mouseup', () => {
    if (!drag) return;
    localStorage.setItem('lbview.sendAreaHeight', String(Math.round(sendArea.getBoundingClientRect().height)));
    handle.classList.remove('dragging');
    document.body.style.cursor = '';
    drag = null;
  });
}

function initLogicChannelResize() {
  const labels = $('logicChannelLabels');
  const handle = $('logicChannelResizer');
  if (!labels || !handle) return;

  const savedWidth = parseInt(localStorage.getItem('lbview.logicChannelWidth'), 10);
  if (Number.isFinite(savedWidth)) {
    _logicLabelWidth = clampNumber(savedWidth, 90, 260);
    labels.style.width = `${_logicLabelWidth}px`;
    handle.style.left = `${_logicLabelWidth}px`;
  }

  let drag = null;
  handle.addEventListener('mousedown', e => {
    drag = { startX: e.clientX, startWidth: _logicLabelWidth };
    handle.classList.add('dragging');
    document.body.style.cursor = 'col-resize';
    e.preventDefault();
  });

  window.addEventListener('mousemove', e => {
    if (!drag) return;
    _logicLabelWidth = clampNumber(drag.startWidth + e.clientX - drag.startX, 90, 260);
    labels.style.width = `${_logicLabelWidth}px`;
    handle.style.left = `${_logicLabelWidth}px`;
    if (typeof renderLogicWaveforms === 'function') renderLogicWaveforms();
  });

  window.addEventListener('mouseup', () => {
    if (!drag) return;
    localStorage.setItem('lbview.logicChannelWidth', String(Math.round(_logicLabelWidth)));
    handle.classList.remove('dragging');
    document.body.style.cursor = '';
    drag = null;
  });
}

