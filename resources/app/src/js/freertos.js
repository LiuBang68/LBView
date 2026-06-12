// ====== FreeRTOS调试 (SystemView协议) ======
// SystemView事件ID
const SYSVIEW_EVT = {
  NOP: 0, OVERFLOW: 1, ISR_ENTER: 2, ISR_EXIT: 3,
  TASK_START_EXEC: 4, TASK_STOP_EXEC: 5, TASK_START_READY: 6, TASK_STOP_READY: 7,
  TASK_CREATE: 8, TASK_INFO: 9, TRACE_START: 10, TRACE_STOP: 11,
  SYSTIME_CYCLES: 12, SYSTIME_US: 13, SYSDESC: 14,
  MARK_START: 15, MARK_STOP: 16, IDLE: 17, ISR_TO_SCHEDULER: 18,
  TIMER_ENTER: 19, TIMER_EXIT: 20, STACK_INFO: 21, MODULEDESC: 22,
  DATA_SAMPLE: 23, INIT: 24, NAME_RESOURCE: 25, PRINT_FORMATTED: 26,
  NUMMODULES: 27, END_CALL: 28, TASK_TERMINATE: 29, EX: 31
};

// FreeRTOS调试状态
let _freertosData = createFreertosState();
let _sysviewBuffer = new Uint8Array(0);
let _sysviewTimestamp = 0;

function createFreertosState(cpuFreq = 72000000, connected = false, options = {}) {
  return {
    connected,
    paused: false,
    tasks: new Map(),
    events: [],
    runSegments: [],
    currentRun: null,
    currentISR: null,
    isrRuns: new Map(),
    timestampBase: 0,
    lastTimestamp: 0,
    switchCount: 0,
    totalEventCount: 0,
    sysDesc: null,
    cpuFreq,
    renderPending: false,
    maxRows: 600,
    maxSegments: 8000,
    timelineWindowMs: 120,
    focusWindowMs: 16,
    eventAutoScroll: options.eventAutoScroll ?? true,
    timelineFollow: options.timelineFollow ?? options.cpuFollow ?? true,
    cpuFollow: options.timelineFollow ?? options.cpuFollow ?? true,
    smartFocus: options.smartFocus ?? true,
    viewEnd: options.viewEnd || options.timelineViewEnd || options.cpuViewEnd || 0,
    viewDrag: null,
    cpuHover: null,
    timelineRowOffset: 0
  };
}

// SystemView变长整数解码
function sysviewDecodeU32(bytes, offset) {
  let value = 0;
  let shift = 0;
  let i = offset;
  while (i < bytes.length) {
    const b = bytes[i++];
    value |= (b & 0x7F) << shift;
    shift += 7;
    if ((b & 0x80) === 0) break;
    if (shift > 28) break; // 防止无限循环
  }
  if (i > bytes.length || (bytes[i - 1] & 0x80)) return null;
  return { value, bytesConsumed: i - offset };
}

function sysviewReadString(bytes, offset, limit) {
  if (offset >= bytes.length) return null;
  const length = bytes[offset++];
  if (length === 255) {
    if (offset + 2 > bytes.length) return null;
    const longLength = (bytes[offset] << 8) | bytes[offset + 1];
    offset += 2;
    if (offset + longLength > bytes.length) return null;
    return {
      value: bytesToAscii(bytes.slice(offset, offset + longLength)),
      bytesConsumed: 3 + longLength
    };
  }
  if (offset + length > bytes.length) return null;
  return {
    value: bytesToAscii(bytes.slice(offset, offset + length)),
    bytesConsumed: 1 + length
  };
}

function bytesToAscii(bytes) {
  return Array.from(bytes).map(b => String.fromCharCode(b)).join('');
}

function sysviewPushU32(params, bytes, cursor) {
  const decoded = sysviewDecodeU32(bytes, cursor.offset);
  if (!decoded) return false;
  params.push(decoded.value);
  cursor.offset += decoded.bytesConsumed;
  return true;
}

// 解析SystemView数据包
function parseSysviewPacket(data) {
  if (data.length < 2) return null;

  let offset = 0;
  const eventId = data[offset++];
  const params = [];

  if (eventId === SYSVIEW_EVT.NOP) {
    return { eventId, timestamp: _sysviewTimestamp, params, totalLen: 1 };
  }

  // ID >= 24 的包自带payload长度，按长度切出payload后再读时间戳。
  if (eventId >= SYSVIEW_EVT.INIT) {
    const lenDec = sysviewDecodeU32(data, offset);
    if (!lenDec) return null;
    const dataLen = lenDec.value;
    offset += lenDec.bytesConsumed;
    if (offset + dataLen > data.length) return null;
    const payload = data.slice(offset, offset + dataLen);
    offset += dataLen;
    parseSysviewPayload(eventId, payload, params);
    const tsDec = sysviewDecodeU32(data, offset);
    if (!tsDec) return null;
    _sysviewTimestamp += tsDec.value;
    return {
      eventId,
      timestamp: _sysviewTimestamp,
      params,
      totalLen: offset + tsDec.bytesConsumed
    };
  }

  const cursor = { offset };
  switch (eventId) {
    case SYSVIEW_EVT.OVERFLOW:
    case SYSVIEW_EVT.ISR_ENTER:
    case SYSVIEW_EVT.TIMER_ENTER:
    case SYSVIEW_EVT.TASK_START_EXEC:
    case SYSVIEW_EVT.TASK_START_READY:
    case SYSVIEW_EVT.TASK_CREATE:
    case SYSVIEW_EVT.TASK_TERMINATE:
      if (!sysviewPushU32(params, data, cursor)) return null;
      break;
    case SYSVIEW_EVT.TASK_STOP_READY:
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      break;
    case SYSVIEW_EVT.TASK_INFO: {
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      const text = sysviewReadString(data, cursor.offset, 32);
      if (!text) return null;
      params.push(text.value);
      cursor.offset += text.bytesConsumed;
      break;
    }
    case SYSVIEW_EVT.SYSTIME_CYCLES:
      if (!sysviewPushU32(params, data, cursor)) return null;
      break;
    case SYSVIEW_EVT.SYSTIME_US:
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      break;
    case SYSVIEW_EVT.SYSDESC: {
      const text = sysviewReadString(data, cursor.offset, 255);
      if (!text) return null;
      params.push(text.value);
      cursor.offset += text.bytesConsumed;
      break;
    }
    case SYSVIEW_EVT.STACK_INFO:
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      if (!sysviewPushU32(params, data, cursor)) return null;
      break;
    case SYSVIEW_EVT.ISR_EXIT:
    case SYSVIEW_EVT.TASK_STOP_EXEC:
    case SYSVIEW_EVT.TRACE_START:
    case SYSVIEW_EVT.TRACE_STOP:
    case SYSVIEW_EVT.IDLE:
    case SYSVIEW_EVT.ISR_TO_SCHEDULER:
      break;
    default:
      // 未支持的短包先按无payload处理，避免阻塞后续实时事件。
      break;
  }

  const tsDec = sysviewDecodeU32(data, cursor.offset);
  if (!tsDec) return null;
  _sysviewTimestamp += tsDec.value;

  return {
    eventId,
    timestamp: _sysviewTimestamp,
    params,
    totalLen: cursor.offset + tsDec.bytesConsumed
  };
}

function parseSysviewPayload(eventId, payload, params) {
  const cursor = { offset: 0 };
  if (eventId === SYSVIEW_EVT.INIT) {
    while (cursor.offset < payload.length) {
      if (!sysviewPushU32(params, payload, cursor)) break;
    }
  } else if (eventId === SYSVIEW_EVT.NAME_RESOURCE) {
    if (sysviewPushU32(params, payload, cursor)) {
      const text = sysviewReadString(payload, cursor.offset, 255);
      if (text) params.push(text.value);
    }
  }
}

function escapeHtml(value) {
  return String(value ?? '').replace(/[&<>"']/g, ch => ({
    '&': '&amp;',
    '<': '&lt;',
    '>': '&gt;',
    '"': '&quot;',
    "'": '&#39;'
  }[ch]));
}

function setText(id, value) {
  const el = $(id);
  if (el) el.textContent = value;
}

function cyclesToMs(cycles) {
  return cycles / (_freertosData.cpuFreq / 1000);
}

function formatTraceTime(cycles) {
  const seconds = cycles / _freertosData.cpuFreq;
  const parts = seconds.toFixed(9).split('.');
  const frac = (parts[1] || '000000000').replace(/(\d{3})(?=\d)/g, '$1 ');
  return `${parts[0]}.${frac}`;
}

function formatDuration(cycles) {
  if (!Number.isFinite(cycles) || cycles <= 0) return '0.000 us';
  const us = cycles / (_freertosData.cpuFreq / 1000000);
  if (us < 1000) return `${us.toFixed(3)} us`;
  if (us < 1000000) return `${(us / 1000).toFixed(3)} ms`;
  return `${(us / 1000000).toFixed(6)} s`;
}

const _freertosCustomColors = new Map();

function getTaskColor(key) {
  if (key === 'idle') return '#7d8fa8';
  if (String(key).toLowerCase() === 'tmr_svc' || String(key).toLowerCase() === 'tmr svc') return '#f48aa2';
  if (key === 'scheduler') return '#b45cff';
  if (key === 'systick' || key === 'isr_15') return '#d94f5f';
  const custom = _freertosCustomColors.get(String(key));
  if (custom) return custom;
  const text = String(key);
  let hash = 0;
  for (let i = 0; i < text.length; i++) hash = ((hash << 5) - hash + text.charCodeAt(i)) | 0;
  const palette = ['#6dd6bd', '#74b7ff', '#f4c35e', '#f07f93', '#a98cff', '#74d66b', '#ff9f58', '#59d4e8'];
  return palette[Math.abs(hash) % palette.length];
}

function isFixedFreertosColorTask(task) {
  const name = String(task?.name || '').trim().toLowerCase();
  return task?.id === 'idle' || name === 'idle' || name === 'tmr svc';
}

function getFixedFreertosTaskColor(task) {
  const name = String(task?.name || '').trim().toLowerCase();
  if (task?.id === 'idle' || name === 'idle') return getTaskColor('idle');
  if (name === 'tmr svc') return getTaskColor('tmr_svc');
  return null;
}

function normalizeFreertosColorKey(key) {
  if (key === 'idle' || key === 'scheduler' || key === 'systick' || key === 'isr_15') return String(key);
  const n = Number(key);
  return Number.isFinite(n) ? String(n) : String(key);
}

function setFreertosTaskColor(key, color) {
  const normalized = normalizeFreertosColorKey(key);
  if (!/^#[0-9a-f]{6}$/i.test(color || '')) return;
  const taskKey = normalized === 'idle' ? 'idle' : Number(normalized);
  const task = _freertosData.tasks.get(taskKey);
  if (isFixedFreertosColorTask(task)) return;
  _freertosCustomColors.set(normalized, color);
  if (task) task.color = color;
  _freertosData.runSegments.forEach(seg => {
    if (normalizeFreertosColorKey(seg.taskId) === normalized) seg.color = color;
  });
  renderFreertosView();
}

function getFreertosRenderColor(key, fallback) {
  return getTaskColor(normalizeFreertosColorKey(key)) || fallback || '#6dd6bd';
}

function ensureFreertosTask(taskId, defaults = {}) {
  const key = taskId === 'idle' ? 'idle' : Number(taskId);
  let task = _freertosData.tasks.get(key);
  if (!task) {
    task = {
      id: key,
      name: defaults.name || (key === 'idle' ? 'Idle' : `Task${key}`),
      prio: defaults.prio ?? '',
      type: key === 'idle' ? 'Idle' : 'Task',
      state: defaults.state || 'ready',
      execTime: 0,
      activations: 0,
      lastRun: 0,
      minRun: 0,
      maxRun: 0,
      stackBase: null,
      stackSize: null,
      stackUsage: null,
      stackTotal: null,
      stackRemain: null,
      stackPeakUsed: null,
      color: getTaskColor(key)
    };
    _freertosData.tasks.set(key, task);
  } else {
    if (defaults.name) task.name = defaults.name;
    if (defaults.prio !== undefined) task.prio = defaults.prio;
    if (defaults.state) task.state = defaults.state;
  }
  const fixedColor = getFixedFreertosTaskColor(task);
  if (fixedColor) {
    task.color = fixedColor;
    _freertosData.runSegments.forEach(seg => {
      if (seg.taskId === task.id) seg.color = fixedColor;
    });
  }
  return task;
}

function pushFreertosEvent(row) {
  _freertosData.totalEventCount++;
  _freertosData.events.push({
    index: _freertosData.totalEventCount,
    timestamp: row.timestamp ?? _freertosData.lastTimestamp,
    context: row.context || '',
    event: row.event || (row.eventKey ? i18n.t(row.eventKey) : ''),
    eventKey: row.eventKey || '',
    resource: row.resource || '',
    detail: row.detail || '',
    kind: row.kind || 'run'
  });
  if (_freertosData.events.length > _freertosData.maxRows) {
    _freertosData.events.splice(0, _freertosData.events.length - _freertosData.maxRows);
  }
}

function closeCurrentRun(timestamp, reason = '') {
  const run = _freertosData.currentRun;
  if (!run || timestamp < run.start) return;

  const duration = Math.max(0, timestamp - run.start);
  const task = ensureFreertosTask(run.taskId, { name: run.name, state: reason === 'idle' ? 'blocked' : 'ready' });
  if (duration > 0) {
    task.execTime += duration;
    task.lastRun = duration;
    task.minRun = task.minRun ? Math.min(task.minRun, duration) : duration;
    task.maxRun = Math.max(task.maxRun || 0, duration);
    _freertosData.runSegments.push({
      type: 'task',
      taskId: run.taskId,
      name: task.name,
      start: run.start,
      end: timestamp,
      color: task.color
    });
    if (_freertosData.runSegments.length > _freertosData.maxSegments) {
      _freertosData.runSegments.splice(0, _freertosData.runSegments.length - _freertosData.maxSegments);
    }
  }
  task.state = 'ready';
  _freertosData.currentRun = null;
  return duration;
}

function startTaskRun(taskId, timestamp) {
  closeCurrentRun(timestamp);
  const task = ensureFreertosTask(taskId);
  task.state = 'running';
  task.activations++;
  _freertosData.currentRun = { taskId, name: task.name, start: timestamp };
  _freertosData.switchCount++;
  pushFreertosEvent({
    timestamp,
    context: task.name,
    eventKey: 'svEvtTaskRun',
    resource: task.name,
    detail: `开始运行，优先级 ${task.prio || '-'}`,
    kind: 'run'
  });
}

function startIdleRun(timestamp) {
  closeCurrentRun(timestamp, 'idle');
  const idle = ensureFreertosTask('idle', { name: 'Idle', state: 'running' });
  idle.activations++;
  _freertosData.currentRun = { taskId: 'idle', name: idle.name, start: timestamp };
  pushFreertosEvent({
    timestamp,
    context: 'Idle',
    eventKey: 'svEvtIdle',
    resource: 'Idle',
    detail: 'CPU进入空闲',
    kind: 'idle'
  });
}

function scheduleFreertosRender() {
  if (_freertosData.renderPending) return;
  _freertosData.renderPending = true;
  requestAnimationFrame(() => {
    _freertosData.renderPending = false;
    renderFreertosView();
  });
}

function getFreertosViewOptions() {
  return {
    eventAutoScroll: _freertosData.eventAutoScroll,
    timelineFollow: _freertosData.timelineFollow,
    cpuFollow: _freertosData.cpuFollow,
    smartFocus: _freertosData.smartFocus,
    viewEnd: _freertosData.viewEnd
  };
}

function toggleFreertosFollow(key) {
  if (!_freertosData) return;
  if (key === 'timelineFollow' || key === 'cpuFollow') {
    const next = !(_freertosData.timelineFollow && _freertosData.cpuFollow);
    if (!next) _freertosData.viewEnd = getFreertosFocusedRange().end;
    _freertosData.timelineFollow = next;
    _freertosData.cpuFollow = next;
  } else {
    _freertosData[key] = !_freertosData[key];
  }
  renderFreertosView();
}

function getLastActiveSegment() {
  for (let i = _freertosData.runSegments.length - 1; i >= 0; i--) {
    const seg = _freertosData.runSegments[i];
    if (seg.taskId !== 'idle' && seg.type !== 'isr') return seg;
  }
  return null;
}

function getFreertosFocusedRange() {
  const baseEnd = Math.max(_freertosData.lastTimestamp, _freertosData.currentRun?.start || 0);
  const follow = _freertosData.timelineFollow && _freertosData.cpuFollow;
  let end = follow ? baseEnd : (_freertosData.viewEnd || baseEnd);
  let windowMs = _freertosData.timelineWindowMs;
  const active = getLastActiveSegment();

  if (follow && _freertosData.smartFocus && active) {
    const activeMs = Math.max(0.05, cyclesToMs(active.end - active.start));
    windowMs = Math.max(_freertosData.focusWindowMs, Math.min(_freertosData.timelineWindowMs, activeMs * 10));
    end = active.end + windowMs * (_freertosData.cpuFreq / 1000) * 0.35;
  }

  const windowCycles = windowMs * (_freertosData.cpuFreq / 1000);
  const start = Math.max(_freertosData.timestampBase, end - windowCycles);
  const range = Math.max(1, end - start);
  _freertosData.viewEnd = end;
  return { start, end, range, windowMs };
}

function setFreertosManualView(viewEnd, windowMs) {
  _freertosData.timelineFollow = false;
  _freertosData.cpuFollow = false;
  _freertosData.viewEnd = Math.max(_freertosData.timestampBase, viewEnd);
  _freertosData.timelineWindowMs = Math.max(0.5, Math.min(10000, windowMs));
  scheduleFreertosRender();
}

function initFreertosCanvasInteraction(canvasId, kind) {
  const canvas = $(canvasId);
  if (!canvas) return;
  const left = kind === 'cpu' ? 52 : 138;
  const getRatio = e => {
    const rect = canvas.getBoundingClientRect();
    return Math.max(0, Math.min(1, (e.clientX - rect.left - left) / Math.max(1, rect.width - left - 12)));
  };

  canvas.addEventListener('wheel', e => {
    e.preventDefault();
    const rect = canvas.getBoundingClientRect();
    const pointerX = e.clientX - rect.left;
    if (kind === 'timeline' && pointerX < left) {
      const rows = getTimelineRows();
      const top = 26;
      const rowH = 24;
      const visibleRows = Math.max(1, Math.floor((rect.height - top - 6) / rowH));
      const maxOffset = Math.max(0, rows.length - visibleRows);
      const deltaRows = e.deltaY > 0 ? 3 : -3;
      _freertosData.timelineRowOffset = clampNumber((_freertosData.timelineRowOffset || 0) + deltaRows, 0, maxOffset);
      scheduleFreertosRender();
      return;
    }
    const range = getFreertosFocusedRange();
    const ratio = getRatio(e);
    const anchor = range.start + ratio * range.range;
    const factor = e.deltaY > 0 ? 1.25 : 0.8;
    const nextWindowMs = Math.max(0.5, Math.min(10000, _freertosData.timelineWindowMs * factor));
    const nextRange = nextWindowMs * (_freertosData.cpuFreq / 1000);
    const nextEnd = anchor + (1 - ratio) * nextRange;
    setFreertosManualView(nextEnd, nextWindowMs);
  }, { passive: false });

  canvas.addEventListener('mousedown', e => {
    if (e.button !== 0) return;
    const range = getFreertosFocusedRange();
    _freertosData.viewDrag = {
      kind,
      x: e.clientX,
      end: range.end,
      range: range.range,
      width: Math.max(1, canvas.getBoundingClientRect().width - left - 12)
    };
  });

  if (kind === 'cpu') {
    canvas.addEventListener('mousemove', e => {
      const rect = canvas.getBoundingClientRect();
      _freertosData.cpuHover = { x: e.clientX - rect.left, y: e.clientY - rect.top };
      scheduleFreertosRender();
    });
    canvas.addEventListener('mouseleave', () => {
      _freertosData.cpuHover = null;
      scheduleFreertosRender();
    });
  }

  window.addEventListener('mousemove', e => {
    const drag = _freertosData.viewDrag;
    if (!drag || drag.kind !== kind) return;
    const dx = e.clientX - drag.x;
    const nextEnd = drag.end - dx / drag.width * drag.range;
    const windowMs = drag.range / (_freertosData.cpuFreq / 1000);
    setFreertosManualView(nextEnd, windowMs);
  });

  window.addEventListener('mouseup', () => {
    if (_freertosData.viewDrag?.kind === kind) _freertosData.viewDrag = null;
  });
}

function updateFreertosToggleButtons() {
  const eventBtn = $('btnFreertosEventAuto');
  const timelineBtn = $('btnFreertosTimelineFollow');
  const cpuBtn = $('btnFreertosCpuFollow');
  if (eventBtn) {
    eventBtn.textContent = i18n.t(_freertosData.eventAutoScroll ? 'svAutoScrollOn' : 'svAutoScrollOff');
    eventBtn.classList.toggle('active', _freertosData.eventAutoScroll);
  }
  if (timelineBtn) {
    timelineBtn.textContent = i18n.t(_freertosData.timelineFollow ? 'svFollowOn' : 'svFollowOff');
    timelineBtn.classList.toggle('active', _freertosData.timelineFollow);
  }
  if (cpuBtn) {
    cpuBtn.textContent = i18n.t(_freertosData.cpuFollow ? 'svFollowOn' : 'svFollowOff');
    cpuBtn.classList.toggle('active', _freertosData.cpuFollow);
  }
}

// 处理SystemView事件
function handleSysviewEvent(packet) {
  if (!packet || _freertosData.paused) return;

  const { eventId, timestamp, params } = packet;
  if (timestamp > 0) _freertosData.lastTimestamp = timestamp;

  switch (eventId) {
    case SYSVIEW_EVT.TRACE_START:
      _freertosData.connected = true;
      _freertosData.timestampBase = timestamp;
      pushFreertosEvent({ timestamp, context: 'System', eventKey: 'svEvtTraceStart', resource: 'SystemView', detail: '开始采集', kind: 'ready' });
      break;

    case SYSVIEW_EVT.TRACE_STOP:
      closeCurrentRun(timestamp);
      _freertosData.connected = false;
      pushFreertosEvent({ timestamp, context: 'System', eventKey: 'svEvtTraceStop', resource: 'SystemView', detail: '停止采集', kind: 'warn' });
      break;

    case SYSVIEW_EVT.SYSDESC:
      if (params[0]) {
        _freertosData.sysDesc = params[0];
        pushFreertosEvent({ timestamp, context: 'System', eventKey: 'svEvtSystemDesc', resource: 'Target', detail: params[0], kind: 'ready' });
      }
      break;

    case SYSVIEW_EVT.TASK_INFO: {
      const taskId = params[0];
      const prio = params[1];
      const name = params[2] || `Task${taskId}`;
      const task = ensureFreertosTask(taskId, { name, prio, state: 'ready' });
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtTaskInfo', resource: task.name, detail: `优先级 ${prio}`, kind: 'ready' });
      break;
    }

    case SYSVIEW_EVT.NAME_RESOURCE: {
      const taskId = params[0];
      const name = params[1];
      if (name) {
        const task = ensureFreertosTask(taskId, { name });
        pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtNameResource', resource: task.name, detail: `资源ID ${taskId}`, kind: 'ready' });
      }
      break;
    }

    case SYSVIEW_EVT.TASK_CREATE: {
      const task = ensureFreertosTask(params[0], { state: 'ready' });
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtTaskCreate', resource: task.name, detail: '任务创建', kind: 'ready' });
      break;
    }

    case SYSVIEW_EVT.TASK_START_READY: {
      const task = ensureFreertosTask(params[0], { state: 'ready' });
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtTaskReady', resource: task.name, detail: '进入就绪态', kind: 'ready' });
      break;
    }

    case SYSVIEW_EVT.TASK_STOP_READY: {
      const task = ensureFreertosTask(params[0], { state: 'blocked' });
      const timeout = params[1] ? `，等待 ${formatDuration(params[1])}` : '';
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtTaskBlocked', resource: task.name, detail: `离开就绪态${timeout}`, kind: 'warn' });
      break;
    }

    case SYSVIEW_EVT.TASK_START_EXEC:
      startTaskRun(params[0], timestamp);
      break;

    case SYSVIEW_EVT.TASK_STOP_EXEC: {
      const run = _freertosData.currentRun;
      const task = run ? ensureFreertosTask(run.taskId) : null;
      const duration = closeCurrentRun(timestamp);
      if (task) {
        pushFreertosEvent({
          timestamp,
          context: task.name,
          eventKey: 'svEvtTaskStop',
          resource: task.name,
          detail: `本次运行 ${formatDuration(duration || 0)}`,
          kind: 'run'
        });
      }
      break;
    }

    case SYSVIEW_EVT.TASK_TERMINATE: {
      const task = ensureFreertosTask(params[0], { state: 'terminated' });
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtTaskTerminate', resource: task.name, detail: '任务删除', kind: 'warn' });
      break;
    }

    case SYSVIEW_EVT.STACK_INFO: {
      const taskId = params[0];
      const task = ensureFreertosTask(taskId);
      task.stackBase = params[1];
      task.stackSize = params[2];
      task.stackUsage = params[3];
      if (params[3]) {
        task.stackTotal = params[2];
        task.stackPeakUsed = params[3];
        task.stackRemain = Math.max(0, task.stackTotal - task.stackPeakUsed);
      } else {
        task.stackTotal = null;
        task.stackRemain = params[2];
        task.stackPeakUsed = null;
      }
      pushFreertosEvent({ timestamp, context: task.name, eventKey: 'svEvtStackInfo', resource: task.name, detail: `剩余 ${task.stackRemain ?? '-'} @ 0x${(task.stackBase || 0).toString(16).toUpperCase()}`, kind: 'ready' });
      break;
    }

    case SYSVIEW_EVT.ISR_ENTER: {
      const isrNum = params[0];
      _freertosData.currentISR = isrNum;
      _freertosData.isrRuns.set(isrNum, timestamp);
      pushFreertosEvent({ timestamp, context: `ISR${isrNum}`, eventKey: 'svEvtIsrEnter', resource: `#${isrNum}`, detail: '进入中断', kind: 'isr' });
      break;
    }

    case SYSVIEW_EVT.ISR_EXIT: {
      const isrNum = _freertosData.currentISR;
      const start = _freertosData.isrRuns.get(isrNum);
      if (start !== undefined && timestamp >= start) {
        _freertosData.runSegments.push({
          type: 'isr',
          taskId: `isr_${isrNum}`,
          name: `ISR${isrNum}`,
          start,
          end: timestamp,
          color: '#ff5c73'
        });
      }
      _freertosData.isrRuns.delete(isrNum);
      _freertosData.currentISR = null;
      pushFreertosEvent({ timestamp, context: `ISR${isrNum ?? ''}`, eventKey: 'svEvtIsrExit', resource: `#${isrNum ?? '-'}`, detail: start !== undefined ? `耗时 ${formatDuration(timestamp - start)}` : '退出中断', kind: 'isr' });
      break;
    }

    case SYSVIEW_EVT.IDLE:
      startIdleRun(timestamp);
      break;

    case SYSVIEW_EVT.ISR_TO_SCHEDULER:
      pushFreertosEvent({ timestamp, context: 'Scheduler', eventKey: 'svEvtScheduler', resource: 'Core 0', detail: '从中断切到调度器', kind: 'isr' });
      break;

    case SYSVIEW_EVT.OVERFLOW:
      pushFreertosEvent({ timestamp, context: 'System', eventKey: 'svEvtOverflow', resource: 'RTT', detail: `丢失 ${params[0] || 0} 个包`, kind: 'warn' });
      break;
  }
}

function updateFreertosUI() {
  renderFreertosView();
}

function renderFreertosView() {
  const totalTime = Math.max(0, _freertosData.lastTimestamp - _freertosData.timestampBase);
  const runTime = totalTime > 0 ? formatDuration(totalTime) : '0ms';
  setText('freertosStatus', _freertosData.connected ? '已连接' : '未连接');
  setText('freertosEventTotal', _freertosData.totalEventCount);
  setText('freertosSwitchCount', _freertosData.switchCount);
  setText('freertosRunTime', runTime);
  setText('freertosTaskCount', Array.from(_freertosData.tasks.keys()).filter(k => k !== 'idle').length);
  setText('freertosTimelineHint', _freertosData.timelineFollow ? i18n.t('svSmartFocus') : i18n.t('svFollowFrozen'));
  setText('freertosCpuHint', _freertosData.cpuFollow ? i18n.t('svNonIdleLoad') : i18n.t('svFollowFrozen'));
  updateFreertosToggleButtons();

  renderFreertosEventList();
  renderFreertosTimelineCanvas();
  renderFreertosCpuCanvas();
  renderFreertosContextTable();
}

function renderFreertosEventList() {
  const body = $('freertosEventList');
  if (!body) return;
  const wrap = $('freertosEventWrap');
  const oldScrollTop = wrap ? wrap.scrollTop : 0;
  const rows = _freertosData.events.slice(-260);
  body.innerHTML = rows.map(row => `
    <tr>
      <td class="col-num">${row.index}</td>
      <td class="col-time">${formatTraceTime(row.timestamp)}</td>
      <td class="col-context">${escapeHtml(row.context)}</td>
      <td class="col-event"><span class="sv-event-icon ${escapeHtml(row.kind)}"></span>${escapeHtml(row.eventKey ? i18n.t(row.eventKey) : row.event)}</td>
      <td class="col-resource">${escapeHtml(row.resource)}</td>
      <td title="${escapeHtml(row.detail)}">${escapeHtml(row.detail)}</td>
    </tr>
  `).join('');
  if (wrap) {
    if (_freertosData.eventAutoScroll) {
      wrap.scrollTop = wrap.scrollHeight;
    } else {
      wrap.scrollTop = oldScrollTop;
    }
  }
}

function getTimelineRows() {
  const rows = [{ key: 'core', name: 'Core 0', type: 'core' }];
  const isrKeys = new Set(_freertosData.runSegments.filter(s => s.type === 'isr').map(s => s.taskId));
  if (isrKeys.has('isr_15')) {
    rows.push({ key: 'isr_15', name: 'SysTick', type: 'isr', color: getTaskColor('isr_15') });
  }
  isrKeys.forEach(key => {
    if (key !== 'isr_15') rows.push({ key, name: String(key).replace('isr_', 'ISR'), type: 'isr' });
  });
  if (_freertosData.events.some(row => row.eventKey === 'svEvtScheduler')) {
    rows.push({ key: 'scheduler', name: 'Scheduler', type: 'scheduler', color: getTaskColor('scheduler') });
  }
  Array.from(_freertosData.tasks.values())
    .filter(task => task.id !== 'idle')
    .sort((a, b) => String(a.name).localeCompare(String(b.name), 'zh-CN'))
    .forEach(task => rows.push({ key: task.id, name: task.name, type: 'task', color: task.color }));
  if (_freertosData.tasks.has('idle') || _freertosData.runSegments.some(s => s.taskId === 'idle')) {
    rows.push({ key: 'idle', name: 'Idle', type: 'idle', color: getTaskColor('idle') });
  }
  return rows;
}

function getCpuRows() {
  return getTimelineRows().filter(row => row.key !== 'core');
}

function prepareCanvas(canvas) {
  const rect = canvas.parentElement.getBoundingClientRect();
  const width = Math.max(1, Math.floor(rect.width));
  const height = Math.max(1, Math.floor(rect.height));
  const dpr = window.devicePixelRatio || 1;
  if (canvas.width !== Math.floor(width * dpr) || canvas.height !== Math.floor(height * dpr)) {
    canvas.width = Math.floor(width * dpr);
    canvas.height = Math.floor(height * dpr);
  }
  const ctx = canvas.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  return { ctx, width, height };
}

function drawClippedText(ctx, text, x, y, maxWidth) {
  const value = String(text ?? '');
  if (maxWidth <= 0 || ctx.measureText(value).width <= maxWidth) {
    ctx.fillText(value, x, y);
    return;
  }
  let clipped = value;
  while (clipped.length > 1 && ctx.measureText(`${clipped}...`).width > maxWidth) {
    clipped = clipped.slice(0, -1);
  }
  ctx.fillText(`${clipped}...`, x, y);
}

function cssVar(name, fallback) {
  return getComputedStyle(document.documentElement).getPropertyValue(name).trim() || fallback;
}

function rgbaFromHex(hex, alpha) {
  const clean = String(hex || '').trim();
  if (!clean.startsWith('#')) return clean;
  const value = clean.length === 4
    ? clean.slice(1).split('').map(ch => ch + ch).join('')
    : clean.slice(1);
  const num = parseInt(value, 16);
  if (!Number.isFinite(num)) return clean;
  return `rgba(${(num >> 16) & 255}, ${(num >> 8) & 255}, ${num & 255}, ${alpha})`;
}

function getCanvasPalette() {
  const bg = cssVar('--bg-primary', '#10182b');
  const panel = cssVar('--bg-secondary', '#16213e');
  const text = cssVar('--text-secondary', '#a0a0b0');
  const primary = cssVar('--text-primary', '#e0e0e0');
  const border = cssVar('--border', '#2a3a5c');
  const accent = cssVar('--accent', '#00d4ff');
  return {
    bg,
    panel,
    text,
    primary,
    border,
    accent,
    rowA: rgbaFromHex(panel, 0.48),
    rowB: rgbaFromHex(panel, 0.28),
    grid: rgbaFromHex(border, 0.72),
    idle: rgbaFromHex(text, 0.28),
    labelBg: rgbaFromHex(panel, 0.88),
    barText: cssVar('--bg-primary', '#10182b')
  };
}

function renderFreertosTimelineCanvas() {
  const canvas = $('freertosTimelineCanvas');
  if (!canvas) return;
  const { ctx, width, height } = prepareCanvas(canvas);
  ctx.clearRect(0, 0, width, height);

  const empty = $('freertosTimelineEmpty');
  const hasData = _freertosData.runSegments.length > 0 || _freertosData.currentRun;
  if (empty) empty.style.display = hasData ? 'none' : 'flex';
  if (!hasData) return;

  const left = 138;
  const top = 26;
  const { start, end, range, windowMs } = getFreertosFocusedRange();
  const rows = getTimelineRows();
  const rowH = 24;
  const visibleCount = Math.max(1, Math.floor((height - top - 6) / rowH));
  const maxOffset = Math.max(0, rows.length - visibleCount);
  _freertosData.timelineRowOffset = clampNumber(_freertosData.timelineRowOffset || 0, 0, maxOffset);
  const rowOffset = _freertosData.timelineRowOffset;
  const visibleRows = rows.slice(rowOffset, rowOffset + visibleCount);
  const plotW = Math.max(1, width - left - 12);
  const contentH = visibleRows.length * rowH;
  const pal = getCanvasPalette();

  ctx.fillStyle = pal.bg;
  ctx.fillRect(0, 0, width, height);
  ctx.fillStyle = pal.text;
  ctx.font = '11px Consolas, Microsoft YaHei';
  ctx.textBaseline = 'middle';

  for (let i = 0; i <= 6; i++) {
    const x = left + (plotW * i / 6);
    const cycles = start + range * i / 6;
    ctx.strokeStyle = i === 6 ? pal.accent : pal.grid;
    ctx.beginPath();
    ctx.moveTo(x, top - 18);
    ctx.lineTo(x, Math.min(height, top + contentH));
    ctx.stroke();
    ctx.fillStyle = i === 6 ? pal.primary : pal.text;
    ctx.fillText(i === 6 ? formatTraceTime(cycles) : `${(cyclesToMs(cycles - end)).toFixed(2)} ms`, x - 28, 12);
  }

  visibleRows.forEach((row, index) => {
    const y = top + index * rowH;
    ctx.fillStyle = index % 2 ? pal.rowA : pal.rowB;
    ctx.fillRect(0, y, width, rowH);
    ctx.strokeStyle = pal.grid;
    ctx.beginPath();
    ctx.moveTo(0, y + rowH);
    ctx.lineTo(width, y + rowH);
    ctx.stroke();

    ctx.fillStyle = row.type === 'isr' ? '#ff8a9a' : row.type === 'idle' ? pal.text : pal.primary;
    drawClippedText(ctx, row.name, 12, y + rowH / 2, left - 22);
  });

  ctx.fillStyle = pal.idle;
  const idleRow = rows.findIndex(row => row.key === 'idle');
  if (idleRow >= rowOffset && idleRow < rowOffset + visibleCount) {
    ctx.fillRect(left, top + (idleRow - rowOffset) * rowH + 4, plotW, rowH - 8);
  }

  const visibleSegments = _freertosData.runSegments.filter(seg => seg.taskId !== 'idle' && seg.end >= start && seg.start <= end);
  if (_freertosData.currentRun) {
    const task = ensureFreertosTask(_freertosData.currentRun.taskId);
    if (_freertosData.currentRun.taskId !== 'idle') {
      visibleSegments.push({
        type: 'task',
        taskId: _freertosData.currentRun.taskId,
        name: task.name,
        start: _freertosData.currentRun.start,
        end: Math.min(end, Math.max(end, _freertosData.lastTimestamp)),
        color: task.color
      });
    }
  }

  visibleSegments.forEach(seg => {
    const rowIndex = rows.findIndex(row => row.key === seg.taskId || (seg.type === 'isr' && row.key === seg.taskId));
    if (rowIndex < 0) return;
    const x1 = left + Math.max(0, (seg.start - start) / range) * plotW;
    const x2 = left + Math.min(1, (seg.end - start) / range) * plotW;
    const barW = Math.max(5, x2 - x1);
    if (rowIndex < rowOffset || rowIndex >= rowOffset + visibleCount) return;
    const y = top + (rowIndex - rowOffset) * rowH + 4;
    ctx.fillStyle = getFreertosRenderColor(seg.taskId, seg.color);
    ctx.globalAlpha = 0.82;
    ctx.fillRect(x1, y, barW, rowH - 8);
    ctx.globalAlpha = 1;
    if (barW > 58) {
      ctx.fillStyle = pal.barText;
      ctx.fillText(`${seg.name} ${formatDuration(seg.end - seg.start)}`, x1 + 4, y + (rowH - 8) / 2);
    }
  });

  ctx.fillStyle = pal.text;
  ctx.fillText(`${windowMs.toFixed(windowMs < 20 ? 1 : 0)} ms`, Math.max(left, width - 74), 12);

  ctx.strokeStyle = pal.accent;
  ctx.beginPath();
  ctx.moveTo(left + plotW, top - 6);
  ctx.lineTo(left + plotW, Math.min(height, top + contentH));
  ctx.stroke();

  if (rows.length > visibleCount) {
    const trackX = left - 8;
    const trackY = top;
    const trackH = Math.max(24, contentH);
    const thumbH = Math.max(18, trackH * visibleCount / rows.length);
    const thumbY = trackY + (trackH - thumbH) * (rowOffset / Math.max(1, maxOffset));
    ctx.fillStyle = rgbaFromHex(pal.border, 0.55);
    ctx.fillRect(trackX, trackY, 4, trackH);
    ctx.fillStyle = pal.accent;
    ctx.fillRect(trackX, thumbY, 4, thumbH);
  }
}

function renderFreertosCpuCanvas() {
  const canvas = $('freertosCpuCanvas');
  if (!canvas) return;
  const { ctx, width, height } = prepareCanvas(canvas);
  ctx.clearRect(0, 0, width, height);

  const empty = $('freertosCpuEmpty');
  const hasCpuData = _freertosData.runSegments.length > 0 || (_freertosData.currentRun && _freertosData.currentRun.taskId !== 'idle');
  if (empty) empty.style.display = hasCpuData ? 'none' : 'flex';
  if (!hasCpuData) return;

  const left = 52;
  const right = 10;
  const top = 12;
  const bottom = 20;
  const { start, range } = getFreertosFocusedRange();
  const plotW = Math.max(1, width - left - 12);
  const plotH = Math.max(1, height - top - bottom);
  const plotBottom = top + plotH;
  const buckets = Math.max(40, Math.min(160, Math.floor(plotW / 9)));
  const bucketCycles = range / buckets;
  const pal = getCanvasPalette();
  const loadSegments = _freertosData.runSegments.slice();
  if (_freertosData.currentRun) {
    const task = ensureFreertosTask(_freertosData.currentRun.taskId);
    loadSegments.push({
      type: 'task',
      taskId: _freertosData.currentRun.taskId,
      name: task.name,
      start: _freertosData.currentRun.start,
      end: start + range,
      color: task.color
    });
  }

  ctx.fillStyle = pal.bg;
  ctx.fillRect(0, 0, width, height);
  ctx.fillStyle = pal.text;
  ctx.font = '11px Consolas, Microsoft YaHei';
  ctx.textBaseline = 'middle';

  ctx.strokeStyle = pal.grid;
  [0, 25, 50, 75, 100].forEach(percent => {
    const y = plotBottom - (percent / 100) * plotH;
    ctx.fillStyle = pal.text;
    ctx.textAlign = 'right';
    ctx.fillText(`${percent}%`, left - 8, y);
    ctx.beginPath();
    ctx.moveTo(left, y);
    ctx.lineTo(width - right, y);
    ctx.stroke();
  });
  ctx.textAlign = 'left';

  for (let i = 0; i <= 6; i++) {
    const x = left + plotW * i / 6;
    ctx.beginPath();
    ctx.moveTo(x, top);
    ctx.lineTo(x, plotBottom);
    ctx.stroke();
  }

  const bucketInfos = [];

  for (let i = 0; i < buckets; i++) {
    const bStart = start + i * bucketCycles;
    const bEnd = bStart + bucketCycles;
    const detailMap = new Map();
    loadSegments.forEach(seg => {
      const overlap = Math.max(0, Math.min(seg.end, bEnd) - Math.max(seg.start, bStart));
      if (overlap <= 0) return;
      const key = normalizeFreertosColorKey(seg.taskId);
      const item = detailMap.get(key) || {
        key,
        name: seg.taskId === 'idle' ? 'Idle' : (seg.name || String(seg.taskId)),
        color: getFreertosRenderColor(seg.taskId, seg.color),
        cycles: 0
      };
      item.cycles += overlap;
      detailMap.set(key, item);
    });

    const details = Array.from(detailMap.values()).sort((a, b) => b.cycles - a.cycles);
    const nonIdleDetails = details.filter(item => item.key !== 'idle');
    const x = left + i * (plotW / buckets);
    const barW = Math.max(1, plotW / buckets - 1);
    let stackY = plotBottom;
    let nonIdleCycles = 0;

    nonIdleDetails.forEach(item => {
      const load = Math.max(0, Math.min(1, item.cycles / bucketCycles));
      if (load <= 0) return;
      nonIdleCycles += item.cycles;
      const barH = Math.max(2, load * plotH);
      ctx.fillStyle = item.color;
      ctx.globalAlpha = 0.88;
      ctx.fillRect(x, stackY - barH, barW, barH);
      ctx.globalAlpha = 1;
      stackY -= barH;
    });

    bucketInfos.push({
      x,
      width: barW,
      start: bStart,
      end: bEnd,
      details,
      nonIdleLoad: Math.max(0, Math.min(1, nonIdleCycles / bucketCycles))
    });
  }

  ctx.strokeStyle = pal.border;
  ctx.beginPath();
  ctx.moveTo(left, top);
  ctx.lineTo(left, plotBottom);
  ctx.lineTo(width - right, plotBottom);
  ctx.stroke();

  const hover = _freertosData.cpuHover;
  if (hover && hover.x >= left && hover.x <= width - right && hover.y >= top && hover.y <= plotBottom) {
    const bucket = bucketInfos.find(item => hover.x >= item.x && hover.x <= item.x + item.width);
    if (bucket) {
      ctx.strokeStyle = pal.accent;
      ctx.beginPath();
      ctx.moveTo(bucket.x + bucket.width / 2, top);
      ctx.lineTo(bucket.x + bucket.width / 2, plotBottom);
      ctx.stroke();

      const lines = [`CPU占用: ${(bucket.nonIdleLoad * 100).toFixed(2)}%`];
      bucket.details.slice(0, 8).forEach(item => {
        lines.push(`${item.name}: ${(item.cycles / bucketCycles * 100).toFixed(2)}%`);
      });
      if (bucket.details.length > 8) lines.push(`还有 ${bucket.details.length - 8} 项...`);

      ctx.font = '11px Consolas, Microsoft YaHei';
      const tipW = Math.min(260, Math.max(150, ...lines.map(line => ctx.measureText(line).width + 18)));
      const tipH = lines.length * 16 + 12;
      let tipX = hover.x + 12;
      let tipY = hover.y + 12;
      if (tipX + tipW > width) tipX = hover.x - tipW - 12;
      if (tipY + tipH > height) tipY = height - tipH - 8;
      tipY = Math.max(6, tipY);

      ctx.fillStyle = rgbaFromHex(cssVar('--bg-secondary', '#16213e'), 0.96);
      ctx.strokeStyle = pal.border;
      ctx.fillRect(tipX, tipY, tipW, tipH);
      ctx.strokeRect(tipX, tipY, tipW, tipH);

      lines.forEach((line, index) => {
        ctx.fillStyle = index === 0 ? pal.primary : pal.text;
        ctx.fillText(line, tipX + 8, tipY + 10 + index * 16);
      });
    }
  }
}

function renderFreertosContextTable() {
  const body = $('freertosContextTable');
  if (!body) return;
  if (document.activeElement?.classList?.contains('sv-color-picker')) return;
  const totalTime = Math.max(1, _freertosData.lastTimestamp - _freertosData.timestampBase);
  const systickSegments = _freertosData.runSegments.filter(seg => seg.taskId === 'isr_15');
  const systickRun = systickSegments.reduce((sum, seg) => sum + Math.max(0, seg.end - seg.start), 0);
  const systickLast = systickSegments.length ? Math.max(0, systickSegments[systickSegments.length - 1].end - systickSegments[systickSegments.length - 1].start) : 0;
  const systickDurations = systickSegments.map(seg => Math.max(0, seg.end - seg.start)).filter(Boolean);
  const schedulerActivations = _freertosData.events.filter(row => row.eventKey === 'svEvtScheduler').length;
  const systemRows = [];
  if (systickSegments.length) {
    systemRows.push({
      id: 'isr_15',
      name: 'SysTick',
      type: '#15',
      color: getTaskColor('isr_15'),
      activations: systickSegments.length,
      execTime: systickRun,
      lastRun: systickLast,
      minRun: systickDurations.length ? Math.min(...systickDurations) : 0,
      maxRun: systickDurations.length ? Math.max(...systickDurations) : 0
    });
  }
  if (schedulerActivations) {
    systemRows.push({
      id: 'scheduler',
      name: 'Scheduler',
      type: 'System',
      color: getTaskColor('scheduler'),
      activations: schedulerActivations,
      execTime: 0,
      lastRun: 0,
      minRun: 0,
      maxRun: 0
    });
  }
  const taskRows = Array.from(_freertosData.tasks.values())
    .sort((a, b) => {
      if (a.id === 'idle') return 1;
      if (b.id === 'idle') return -1;
      return b.execTime - a.execTime;
    });
  const rows = systemRows.concat(taskRows);

  body.innerHTML = rows.map(task => {
    const cpu = (task.execTime / totalTime * 100).toFixed(2);
    const stackBase = task.stackBase != null ? `0x${(task.stackBase || 0).toString(16).toUpperCase()}` : '';
    const stackTotal = task.stackTotal ?? '-';
    const stackRemain = task.stackRemain ?? task.stackSize ?? '-';
    const stackPeak = task.stackPeakUsed ?? '-';
    const displayName = task.name;
    const type = task.type || (task.id === 'idle' ? 'Idle' : `@${task.prio || '-'}`);
    const coreText = 'Core 0';
    const colorKey = normalizeFreertosColorKey(task.id);
    const fixedColor = getFixedFreertosTaskColor(task);
    const colorControl = fixedColor
      ? `<span class="sv-color-dot" style="background:${fixedColor}" title="固定颜色"></span>`
      : `<input class="sv-color-picker" type="color" value="${escapeHtml(task.color || getTaskColor(colorKey))}" data-task-key="${escapeHtml(colorKey)}" title="修改任务颜色">`;
    return `
      <tr>
        <td class="col-name">${colorControl}${escapeHtml(displayName)}</td>
        <td class="col-type">${escapeHtml(type)}</td>
        <td class="col-core">${escapeHtml(coreText)}</td>
        <td class="col-stack">${escapeHtml(stackBase)}</td>
        <td class="col-wide">${escapeHtml(stackTotal)}</td>
        <td class="col-wide">${escapeHtml(stackRemain)}</td>
        <td class="col-wide">${escapeHtml(stackPeak)}</td>
        <td class="col-num-small">${task.activations || 0}</td>
        <td class="col-wide">${formatDuration(task.execTime)}</td>
        <td class="col-wide">${cpu}%</td>
        <td class="col-wide">${formatDuration(task.lastRun)}</td>
        <td class="col-wide">${formatDuration(task.minRun)}</td>
        <td class="col-wide">${formatDuration(task.maxRun)}</td>
      </tr>
    `;
  }).join('');
}

// 处理RTT通道1的SystemView数据
function handleSysviewData(data) {
  if (window.__LBVIEW_DEBUG_SYSVIEW) {
    console.log('[FreeRTOS] 收到SystemView数据:', data.length, 'bytes', Array.from(data.slice(0, 20)).map(b => b.toString(16).padStart(2, '0')).join(' '));
  }

  const merged = new Uint8Array(_sysviewBuffer.length + data.length);
  merged.set(_sysviewBuffer);
  merged.set(data, _sysviewBuffer.length);
  _sysviewBuffer = merged;

  let offset = 0;
  let packetCount = 0;
  while (offset < _sysviewBuffer.length) {
    // SystemView启动时会先发一段0同步包，不带时间戳，直接跳过。
    if (_sysviewBuffer[offset] === 0) {
      let zeroCount = 0;
      while (offset + zeroCount < _sysviewBuffer.length && _sysviewBuffer[offset + zeroCount] === 0) {
        zeroCount++;
      }
      if (zeroCount >= 4) {
        offset += zeroCount;
        continue;
      }
    }

    const packet = parseSysviewPacket(_sysviewBuffer.slice(offset));
    if (packet && packet.totalLen > 0) {
      packetCount++;
      handleSysviewEvent(packet);
      offset += packet.totalLen;
    } else {
      if (_sysviewBuffer.length - offset < 8) {
        break;
      }
      if (window.__LBVIEW_DEBUG_SYSVIEW) {
        console.warn('[FreeRTOS] 无法解析包，跳过字节:', _sysviewBuffer[offset]?.toString(16));
      }
      offset++;
    }
  }

  _sysviewBuffer = _sysviewBuffer.slice(offset);
  if (_sysviewBuffer.length > 4096) {
    _sysviewBuffer = _sysviewBuffer.slice(-1024);
  }

  if (packetCount > 0) {
    scheduleFreertosRender();
  }
  if (window.__LBVIEW_DEBUG_SYSVIEW) {
    console.log('[FreeRTOS] 解析了', packetCount, '个包');
  }
}

// 清空FreeRTOS数据
function clearFreertosData() {
  const cpuFreq = _freertosData.cpuFreq || parseInt($('freertosCpuFreq')?.value) || 72000000;
  _freertosData = createFreertosState(cpuFreq, _rttConnected && _freertosMode, getFreertosViewOptions());
  _sysviewBuffer = new Uint8Array(0);
  _sysviewTimestamp = 0;
  updateFreertosUI();
}

