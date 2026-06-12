// ====== 逻辑分析仪 ======
let _logicDevice = null;
let _logicCapturedData = null;
let _logicSampleRate = 24000000;
let _logicSampleCount = 100000;
let _logicTransitions = Array.from({ length: 8 }, () => []);
let _logicDecoders = [];
let _logicIsCapturing = false;
let _logicIsContinuous = false;
let _logicEnabledChannels = [true, true, true, true, true, true, true, true];
let _logicTriggerChannel = 'none';
let _logicTriggerEdge = 'f';
let _logicChannelProtocols = ['none', 'none', 'none', 'none', 'none', 'none', 'none', 'none'];
let _logicChannelBauds = [115200, 115200, 115200, 115200, 115200, 115200, 115200, 115200];
let _logicChannelEncodings = ['utf-8', 'utf-8', 'utf-8', 'utf-8', 'utf-8', 'utf-8', 'utf-8', 'utf-8'];
let _logicChannelFormats = ['ascii', 'ascii', 'ascii', 'ascii', 'ascii', 'ascii', 'ascii', 'ascii'];
let _logicSpiParams = { cpol: 0, cpha: 0 };

// 视图属性
let _logicZoom = 100; // 每个像素代表多少个 sample
let _logicScrollOffset = 0;
let _logicCanvas = null;
let _logicCtx = null;
let _logicCursors = {
  a: null, // sample index
  b: null, // sample index
  dragging: null // 'a' or 'b' or null
};
let _logicMouseX = -1;
let _logicMouseY = -1;
let _logicLabelWidth = 140;

function renderChannelLabels() {
  const container = $('logicChannelLabels');
  if (!container || !_logicCanvas) return;
  container.style.width = `${_logicLabelWidth}px`;
  const channelResizer = $('logicChannelResizer');
  if (channelResizer) channelResizer.style.left = `${_logicLabelWidth}px`;
  container.innerHTML = '';
  
  const height = _logicCanvas.height / (window.devicePixelRatio || 1);
  const rulerHeight = 35;
  
  const enabledChannels = [];
  for (let ch = 0; ch < 8; ch++) {
    if (_logicEnabledChannels[ch]) {
      enabledChannels.push(ch);
    }
  }
  
  if (enabledChannels.length === 0) return;
  const chHeight = (height - rulerHeight) / enabledChannels.length;
  
  enabledChannels.forEach((ch, idx) => {
    const card = document.createElement('div');
    card.className = 'channel-label-card';
    card.style.position = 'absolute';
    card.style.left = '0';
    card.style.width = `${_logicLabelWidth}px`;
    card.style.top = (idx * chHeight) + 'px';
    card.style.height = chHeight + 'px';
    card.style.borderBottom = '1px solid #e2e8f0';
    card.style.display = 'flex';
    card.style.flexDirection = 'column';
    card.style.justifyContent = 'center';
    card.style.alignItems = 'stretch';
    card.style.padding = '4px 8px';
    card.style.boxSizing = 'border-box';
    card.style.background = '#f8fafc';
    card.style.overflow = 'hidden';
    
    const triggerChan = _logicTriggerChannel;
    const triggerEdge = _logicTriggerEdge;
    const currentProto = _logicChannelProtocols[ch];
    
    card.innerHTML = `
      <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
        <span style="font-weight:700; font-size:12px; color:#1e293b;">D${ch}</span>
        <button class="ch-config-btn" style="padding: 2px 5px; font-size: 11px; cursor: pointer; background: #f1f5f9; border: 1px solid #cbd5e1; border-radius: 4px; color: #475569;" title="设置">⚙️</button>
      </div>
      <div style="display:flex; flex-wrap:wrap; gap:4px; margin-top:2px;">
        ${triggerChan === 'D' + ch ? `<span style="font-size:9px; background:#fef3c7; color:#d97706; padding:1px 3px; border-radius:3px; border:1px solid #fde68a; white-space:nowrap;">触发: ${triggerEdge === 'r' ? '↑' : triggerEdge === 'f' ? '↓' : triggerEdge === '1' ? '高' : '低'}</span>` : ''}
        ${currentProto !== 'none' ? `<span style="font-size:9px; background:#dbeafe; color:#2563eb; padding:1px 3px; border-radius:3px; border:1px solid #bfdbfe; white-space:nowrap;">${currentProto.toUpperCase().replace('_', ' ')}</span>` : ''}
      </div>
    `;
    
    const configBtn = card.querySelector('.ch-config-btn');
    configBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      openChannelConfigPopover(ch, card.getBoundingClientRect(), chHeight, idx);
    });
    
    container.appendChild(card);
  });
}

function openChannelConfigPopover(ch, rect, chHeight, idx) {
  // Remove any existing popover first
  const existing = document.getElementById('logicConfigPopover');
  if (existing) existing.remove();

  const popover = document.createElement('div');
  popover.id = 'logicConfigPopover';
  popover.style.position = 'absolute';
  popover.style.left = `${_logicLabelWidth + 2}px`;
  
  // Keep popover inside the container boundaries
  const containerHeight = $('logicWaveformContainer').clientHeight;
  let topPos = (idx * chHeight) + 35; // 35px offset for ruler
  if (topPos + 220 > containerHeight) {
    topPos = Math.max(35, containerHeight - 230);
  }
  popover.style.top = topPos + 'px';
  popover.style.width = '200px';
  popover.style.background = '#ffffff';
  popover.style.border = '1px solid #cbd5e1';
  popover.style.borderRadius = '6px';
  popover.style.boxShadow = '0 10px 15px -3px rgba(0, 0, 0, 0.1), 0 4px 6px -2px rgba(0, 0, 0, 0.05)';
  popover.style.padding = '10px';
  popover.style.zIndex = '1000';
  popover.style.display = 'flex';
  popover.style.flexDirection = 'column';
  popover.style.gap = '8px';

  const triggerChan = _logicTriggerChannel;
  const triggerEdge = _logicTriggerEdge;
  const currentProto = _logicChannelProtocols[ch];

  let subHtml = '';
  if (currentProto === 'uart_rx') {
    subHtml = `
      <div style="display:flex; flex-direction:column; gap:4px; border-top:1px solid #f1f5f9; padding-top:6px;">
        <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
          <span style="font-size:11px; color:#475569; font-weight:500;">波特率</span>
          <select id="pop-uart-baud" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
            <option value="9600" ${_logicChannelBauds[ch] === 9600 ? 'selected' : ''}>9600</option>
            <option value="19200" ${_logicChannelBauds[ch] === 19200 ? 'selected' : ''}>19200</option>
            <option value="38400" ${_logicChannelBauds[ch] === 38400 ? 'selected' : ''}>38400</option>
            <option value="57600" ${_logicChannelBauds[ch] === 57600 ? 'selected' : ''}>57600</option>
            <option value="115200" ${_logicChannelBauds[ch] === 115200 ? 'selected' : ''}>115200</option>
            <option value="921600" ${_logicChannelBauds[ch] === 921600 ? 'selected' : ''}>921600</option>
          </select>
        </div>
        <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
          <span style="font-size:11px; color:#475569; font-weight:500;">编码</span>
          <select id="pop-uart-enc" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
            <option value="utf-8" ${_logicChannelEncodings[ch] === 'utf-8' ? 'selected' : ''}>UTF-8</option>
            <option value="gbk" ${_logicChannelEncodings[ch] === 'gbk' ? 'selected' : ''}>GBK</option>
            <option value="ascii" ${_logicChannelEncodings[ch] === 'ascii' ? 'selected' : ''}>ASCII</option>
          </select>
        </div>
        <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
          <span style="font-size:11px; color:#475569; font-weight:500;">数据格式</span>
          <select id="pop-uart-fmt" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
            <option value="ascii" ${_logicChannelFormats[ch] === 'ascii' ? 'selected' : ''}>ASCII</option>
            <option value="hex" ${_logicChannelFormats[ch] === 'hex' ? 'selected' : ''}>HEX</option>
            <option value="dec" ${_logicChannelFormats[ch] === 'dec' ? 'selected' : ''}>DEC</option>
            <option value="bin" ${_logicChannelFormats[ch] === 'bin' ? 'selected' : ''}>BIN</option>
          </select>
        </div>
      </div>
    `;
  } else if (currentProto === 'spi_mosi' || currentProto === 'spi_miso') {
    subHtml = `
      <div style="display:flex; flex-direction:column; gap:4px; border-top:1px solid #f1f5f9; padding-top:6px;">
        <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
          <span style="font-size:11px; color:#475569; font-weight:500;">CPOL</span>
          <select id="pop-spi-cpol" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
            <option value="0" ${_logicSpiParams.cpol === 0 ? 'selected' : ''}>0</option>
            <option value="1" ${_logicSpiParams.cpol === 1 ? 'selected' : ''}>1</option>
          </select>
        </div>
        <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
          <span style="font-size:11px; color:#475569; font-weight:500;">CPHA</span>
          <select id="pop-spi-cpha" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
            <option value="0" ${_logicSpiParams.cpha === 0 ? 'selected' : ''}>0</option>
            <option value="1" ${_logicSpiParams.cpha === 1 ? 'selected' : ''}>1</option>
          </select>
        </div>
      </div>
    `;
  }

  popover.innerHTML = `
    <div style="display:flex; justify-content:space-between; align-items:center; border-bottom:1px solid #f1f5f9; padding-bottom:4px;">
      <span style="font-weight:600; font-size:12px; color:#1e293b;">D${ch} 通道设置</span>
      <span id="close-popover-btn" style="cursor:pointer; font-size:14px; font-weight:bold; color:#94a3b8; line-height:1;">&times;</span>
    </div>
    <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
      <span style="font-size:11px; color:#475569; font-weight:500;">触发设置</span>
      <select id="pop-trigger-select" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
        <option value="none" ${triggerChan !== 'D' + ch ? 'selected' : ''}>无触发</option>
        <option value="r" ${triggerChan === 'D' + ch && triggerEdge === 'r' ? 'selected' : ''}>上升沿 ↑</option>
        <option value="f" ${triggerChan === 'D' + ch && triggerEdge === 'f' ? 'selected' : ''}>下降沿 ↓</option>
        <option value="1" ${triggerChan === 'D' + ch && triggerEdge === '1' ? 'selected' : ''}>高电平 ¯</option>
        <option value="0" ${triggerChan === 'D' + ch && triggerEdge === '0' ? 'selected' : ''}>低电平 _</option>
      </select>
    </div>
    <div style="display:flex; justify-content:space-between; align-items:center; width:100%;">
      <span style="font-size:11px; color:#475569; font-weight:500;">协议类型</span>
      <select id="pop-proto-select" style="font-size:11px; padding:2px; border:1px solid #cbd5e1; border-radius:3px; background:#fff; width:100px;">
        <option value="none" ${currentProto === 'none' ? 'selected' : ''}>无</option>
        <option value="uart_rx" ${currentProto === 'uart_rx' ? 'selected' : ''}>UART RX</option>
        <option value="i2c_scl" ${currentProto === 'i2c_scl' ? 'selected' : ''}>I2C SCL</option>
        <option value="i2c_sda" ${currentProto === 'i2c_sda' ? 'selected' : ''}>I2C SDA</option>
        <option value="spi_cs" ${currentProto === 'spi_cs' ? 'selected' : ''}>SPI CS</option>
        <option value="spi_clk" ${currentProto === 'spi_clk' ? 'selected' : ''}>SPI CLK</option>
        <option value="spi_mosi" ${currentProto === 'spi_mosi' ? 'selected' : ''}>SPI MOSI</option>
        <option value="spi_miso" ${currentProto === 'spi_miso' ? 'selected' : ''}>SPI MISO</option>
      </select>
    </div>
    ${subHtml}
  `;

  // Attach to the container
  $('logicWaveformContainer').appendChild(popover);

  // Close button
  popover.querySelector('#close-popover-btn').addEventListener('click', () => {
    popover.remove();
  });

  // Listen for changes
  const popTrig = popover.querySelector('#pop-trigger-select');
  popTrig.addEventListener('change', () => {
    const val = popTrig.value;
    if (val === 'none') {
      if (_logicTriggerChannel === 'D' + ch) {
        _logicTriggerChannel = 'none';
      }
    } else {
      _logicTriggerChannel = 'D' + ch;
      _logicTriggerEdge = val;
    }
    renderChannelLabels();
  });

  const popProto = popover.querySelector('#pop-proto-select');
  popProto.addEventListener('change', () => {
    _logicChannelProtocols[ch] = popProto.value;
    runLogicDecoders();
    renderChannelLabels();
    renderLogicWaveforms();
    // Reopen popover to show/hide sub options
    openChannelConfigPopover(ch, rect, chHeight, idx);
  });

  if (currentProto === 'uart_rx') {
    const popBaud = popover.querySelector('#pop-uart-baud');
    popBaud.addEventListener('change', () => {
      _logicChannelBauds[ch] = parseInt(popBaud.value);
      runLogicDecoders();
      renderLogicWaveforms();
    });
    const popEnc = popover.querySelector('#pop-uart-enc');
    popEnc.addEventListener('change', () => {
      _logicChannelEncodings[ch] = popEnc.value;
      runLogicDecoders();
      renderLogicWaveforms();
    });
    const popFmt = popover.querySelector('#pop-uart-fmt');
    popFmt.addEventListener('change', () => {
      _logicChannelFormats[ch] = popFmt.value;
      runLogicDecoders();
      renderLogicWaveforms();
    });
  } else if (currentProto === 'spi_mosi' || currentProto === 'spi_miso') {
    const popCpol = popover.querySelector('#pop-spi-cpol');
    popCpol.addEventListener('change', () => {
      _logicSpiParams.cpol = parseInt(popCpol.value);
      runLogicDecoders();
      renderLogicWaveforms();
    });
    const popCpha = popover.querySelector('#pop-spi-cpha');
    popCpha.addEventListener('change', () => {
      _logicSpiParams.cpha = parseInt(popCpha.value);
      runLogicDecoders();
      renderLogicWaveforms();
    });
  }
}

function initLogicAnalyzer() {
  _logicCanvas = $('logicCanvas');
  if (!_logicCanvas) return;
  _logicCtx = _logicCanvas.getContext('2d');

  // 绑定配置按钮
  $('btnLogicScan').addEventListener('click', scanLogicDevices);
  $('btnLogicZadig').addEventListener('click', openLogicZadig);
  $('btnLogicCapture').addEventListener('click', toggleLogicCapture);
  // 绑定显示通道按钮切换事件
  document.querySelectorAll('.ch-toggle-btn').forEach(btn => {
    btn.addEventListener('click', () => {
      const ch = parseInt(btn.getAttribute('data-ch'));
      const active = !btn.classList.contains('active');
      
      const activeCount = _logicEnabledChannels.filter(c => c).length;
      if (!active && activeCount <= 1) {
        alert('请至少保留一个显示通道！');
        return;
      }
      
      _logicEnabledChannels[ch] = active;
      if (active) {
        btn.classList.add('active');
      } else {
        btn.classList.remove('active');
      }
      
      renderChannelLabels();
      renderLogicWaveforms();
    });
  });

  // 初始化渲染通道卡片
  renderChannelLabels();

  document.addEventListener('click', (e) => {
    const popover = document.getElementById('logicConfigPopover');
    if (popover && !popover.contains(e.target) && !e.target.classList.contains('ch-config-btn')) {
      popover.remove();
    }
  });

  // 绑定工具栏按钮
  $('btnLogicZoomIn').addEventListener('click', () => zoomLogic(0.7));
  $('btnLogicZoomOut').addEventListener('click', () => zoomLogic(1.4));
  $('btnLogicZoomFit').addEventListener('click', zoomLogicFit);
  $('btnLogicClear').addEventListener('click', clearLogicData);
  $('btnLogicExport').addEventListener('click', exportLogicCSV);

  const btnCont = $('btnLogicContinuous');
  if (btnCont) {
    btnCont.addEventListener('click', toggleLogicContinuousCapture);
  }

  const searchInput = $('logicDecodedSearch');
  if (searchInput) {
    searchInput.addEventListener('input', (e) => {
      updateDecodedTable(e.target.value);
    });
  }

  // 窗口改变大小时重新计算 Canvas 大小
  window.addEventListener('resize', resizeLogicCanvas);

  // 接收来自主进程的连续采集数据流
  ipcRenderer.on('logic-data-chunk', (event, newBytes) => {
    if (!_logicIsCapturing) return;

    const oldLength = _logicCapturedData ? _logicCapturedData.length : 0;
    let slicedOffset = 0;
    let lastByteOfOld = 0;

    if (oldLength > 0) {
      lastByteOfOld = _logicCapturedData[oldLength - 1];
    }

    if (!oldLength) {
      _logicCapturedData = newBytes;
      _logicTransitions = extractTransitions(newBytes);
    } else {
      const totalLen = oldLength + newBytes.length;
      const combined = new Uint8Array(totalLen);
      combined.set(_logicCapturedData, 0);
      combined.set(newBytes, oldLength);

      const maxWindow = Math.max(2000000, _logicSampleRate * 2);
      if (combined.length > maxWindow) {
        slicedOffset = combined.length - maxWindow;
        _logicCapturedData = combined.slice(slicedOffset);
      } else {
        _logicCapturedData = combined;
      }

      // 增量式提取跳变沿，极大降低大缓冲区 CPU 占用，防止丢包/卡顿
      appendTransitionsIncremental(newBytes, oldLength, slicedOffset, lastByteOfOld);
    }

    _logicSampleCount = _logicCapturedData.length;
    $('logicStatusText').textContent = `正在连续采集 (样本数: ${_logicSampleCount})...`;
    $('logicStatusText').style.color = 'var(--warning)';

    // Update bottom right timer label
    const elapsedSeconds = _logicSampleCount / _logicSampleRate;
    const timerLabel = $('logicCaptureTimerLabel');
    if (timerLabel) {
      timerLabel.textContent = `已采集: ${elapsedSeconds.toFixed(1)}s`;
      timerLabel.style.display = 'block';
    }

    runLogicDecoders();

    const width = _logicCanvas.width / (window.devicePixelRatio || 1);
    const labelWidthVal = _logicLabelWidth;
    const waveWidthVal = width - labelWidthVal;
    _logicScrollOffset = Math.max(0, _logicSampleCount - waveWidthVal * _logicZoom);

    // 隐藏空白提示并渲染
    $('logicEmptyHint').style.display = 'none';
    renderLogicWaveforms();
  });

  // 增量式跳变沿提取函数
  function appendTransitionsIncremental(newBytes, oldLength, slicedOffset, lastByteOfOld) {
    if (!_logicTransitions || _logicTransitions[0].length === 0) {
      _logicTransitions = extractTransitions(_logicCapturedData);
      return;
    }

    // 1. 弹出每个通道原有的末尾边界标记
    for (let ch = 0; ch < 8; ch++) {
      if (_logicTransitions[ch].length > 0) {
        _logicTransitions[ch].pop();
      }
    }

    // 2. 计算新数据段中的跳变沿
    let lastByte = lastByteOfOld;
    for (let i = 0; i < newBytes.length; i++) {
      const byte = newBytes[i];
      if (byte !== lastByte) {
        const diff = byte ^ lastByte;
        const indexInCombined = oldLength + i;
        for (let ch = 0; ch < 8; ch++) {
          if ((diff >> ch) & 1) {
            const state = (byte >> ch) & 1;
            _logicTransitions[ch].push({ index: indexInCombined, state });
          }
        }
        lastByte = byte;
      }
    }

    // 3. 重新为新组合的数据添加末尾边界标记
    const unslicedTotalLen = oldLength + newBytes.length;
    for (let ch = 0; ch < 8; ch++) {
      const lastState = _logicTransitions[ch].length > 0 
        ? _logicTransitions[ch][_logicTransitions[ch].length - 1].state 
        : 0;
      _logicTransitions[ch].push({ index: unslicedTotalLen - 1, state: lastState });
    }

    // 4. 如果发生了滑动窗口裁剪，则需对所有已有跳变沿的索引进行偏移对齐，并裁剪无效节点
    if (slicedOffset > 0) {
      for (let ch = 0; ch < 8; ch++) {
        const oldTransitions = _logicTransitions[ch];
        const newTransitions = [];

        // 寻找滑动点 (slicedOffset) 处的电平状态
        let stateAtSlicePoint = 0;
        for (let i = 0; i < oldTransitions.length; i++) {
          if (oldTransitions[i].index <= slicedOffset) {
            stateAtSlicePoint = oldTransitions[i].state;
          } else {
            break;
          }
        }

        // 重新在新缓冲区的开头 (0 处) 记录初始状态
        newTransitions.push({ index: 0, state: stateAtSlicePoint });

        // 将落在 slicedOffset 之后的跳变沿的索引减去偏移值并保存
        for (let i = 0; i < oldTransitions.length; i++) {
          const trans = oldTransitions[i];
          if (trans.index > slicedOffset) {
            newTransitions.push({
              index: trans.index - slicedOffset,
              state: trans.state
            });
          }
        }

        _logicTransitions[ch] = newTransitions;
      }
    }
  }
  
  // 鼠标交互事件
  let isPanning = false;
  let lastMouseX = 0;
  const labelWidth = _logicLabelWidth;

  _logicCanvas.addEventListener('mousedown', e => {
    if (!_logicCapturedData) return;
    const rect = _logicCanvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;

    if (x < labelWidth) return; // 点击了左侧通道标签区域

    // 检查是否点击在 Cursors 附近
    const waveWidth = rect.width - labelWidth;
    const clickMargin = 8; // 允许的点击误差(像素)

    if (_logicCursors.a !== null) {
      const curAx = labelWidth + (_logicCursors.a - _logicScrollOffset) / _logicZoom;
      if (Math.abs(x - curAx) < clickMargin) {
        _logicCursors.dragging = 'a';
        return;
      }
    }
    if (_logicCursors.b !== null) {
      const curBx = labelWidth + (_logicCursors.b - _logicScrollOffset) / _logicZoom;
      if (Math.abs(x - curBx) < clickMargin) {
        _logicCursors.dragging = 'b';
        return;
      }
    }

    // 否则开始拖拽平移
    isPanning = true;
    lastMouseX = e.clientX;
  });

  _logicCanvas.addEventListener('mousemove', e => {
    if (!_logicCapturedData) return;
    const rect = _logicCanvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    const y = e.clientY - rect.top;
    const waveWidth = rect.width - labelWidth;

    _logicMouseX = x;
    _logicMouseY = y;

    if (_logicCursors.dragging) {
      const sampleIdx = Math.round(_logicScrollOffset + (x - labelWidth) * _logicZoom);
      const clampedSample = Math.max(0, Math.min(_logicSampleCount - 1, sampleIdx));
      _logicCursors[_logicCursors.dragging] = clampedSample;
      renderLogicWaveforms();
      return;
    }

    if (isPanning) {
      const dx = e.clientX - lastMouseX;
      _logicScrollOffset -= dx * _logicZoom;
      const maxScroll = Math.max(0, _logicSampleCount - waveWidth * _logicZoom);
      _logicScrollOffset = Math.max(0, Math.min(maxScroll, _logicScrollOffset));
      lastMouseX = e.clientX;
    }
    renderLogicWaveforms();
  });

  _logicCanvas.addEventListener('mouseup', () => {
    _logicCursors.dragging = null;
    isPanning = false;
  });

  _logicCanvas.addEventListener('mouseleave', () => {
    _logicCursors.dragging = null;
    isPanning = false;
    _logicMouseX = -1;
    _logicMouseY = -1;
    renderLogicWaveforms();
  });

  _logicCanvas.addEventListener('wheel', e => {
    if (!_logicCapturedData) return;
    e.preventDefault();

    const rect = _logicCanvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    if (x < labelWidth) return;

    const waveWidth = rect.width - labelWidth;
    const mouseSample = _logicScrollOffset + (x - labelWidth) * _logicZoom;

    // 缩放系数
    if (e.deltaY < 0) {
      _logicZoom = Math.max(0.001, _logicZoom * 0.8);
    } else {
      _logicZoom = Math.min(100000, _logicZoom * 1.25);
    }

    _logicScrollOffset = mouseSample - (x - labelWidth) * _logicZoom;
    const maxScroll = Math.max(0, _logicSampleCount - waveWidth * _logicZoom);
    _logicScrollOffset = Math.max(0, Math.min(maxScroll, _logicScrollOffset));

    renderLogicWaveforms();
  });

  _logicCanvas.addEventListener('dblclick', e => {
    if (!_logicCapturedData) return;
    const rect = _logicCanvas.getBoundingClientRect();
    const x = e.clientX - rect.left;
    if (x < labelWidth) return;

    const sampleIdx = Math.round(_logicScrollOffset + (x - labelWidth) * _logicZoom);
    const clampedSample = Math.max(0, Math.min(_logicSampleCount - 1, sampleIdx));

    if (_logicCursors.a === null) {
      _logicCursors.a = clampedSample;
    } else if (_logicCursors.b === null) {
      _logicCursors.b = clampedSample;
    } else {
      _logicCursors.a = null;
      _logicCursors.b = null;
    }
    renderLogicWaveforms();
  });

  // 初始扫描设备
  scanLogicDevices();
  resizeLogicCanvas();
}

function resizeLogicCanvas() {
  if (!_logicCanvas) return;
  const parent = _logicCanvas.parentElement;
  const dpr = window.devicePixelRatio || 1;
  const width = parent.clientWidth;
  const height = parent.clientHeight || 450;
  
  _logicCanvas.width = width * dpr;
  _logicCanvas.height = height * dpr;
  _logicCanvas.style.width = width + 'px';
  _logicCanvas.style.height = height + 'px';
  
  _logicCtx.scale(dpr, dpr);
  renderLogicWaveforms();
}

async function scanLogicDevices() {
  $('logicDeviceStatus').textContent = '正在扫描...';
  $('logicDeviceStatus').style.color = 'var(--text-secondary)';
  try {
    const res = await ipcRenderer.invoke('logic-scan');
    if (res.success) {
      _logicDevice = res.device;
      $('logicDeviceStatus').textContent = res.device;
      $('logicDeviceStatus').style.color = 'var(--success)';
      $('logicStatusText').textContent = '已连接: ' + res.device;
    } else {
      _logicDevice = null;
      $('logicDeviceStatus').textContent = res.error || '未检测到兼容的逻辑分析仪';
      $('logicDeviceStatus').style.color = 'var(--danger)';
      $('logicStatusText').textContent = '未连接设备';
    }
  } catch (err) {
    _logicDevice = null;
    $('logicDeviceStatus').textContent = '扫描出错: ' + err.message;
    $('logicDeviceStatus').style.color = 'var(--danger)';
    $('logicStatusText').textContent = '未连接设备';
  }
}

async function openLogicZadig() {
  try {
    await ipcRenderer.invoke('logic-open-zadig');
  } catch (err) {
    alert('打开 Zadig 失败: ' + err.message);
  }
}

function formatTime(seconds) {
  const absSec = Math.abs(seconds);
  if (absSec >= 1) {
    return seconds.toFixed(3) + ' s';
  }
  if (absSec >= 0.001) {
    return (seconds * 1000).toFixed(3) + ' ms';
  }
  if (absSec >= 0.000001) {
    return (seconds * 1000000).toFixed(3) + ' μs';
  }
  if (absSec >= 0.000000001) {
    return (seconds * 1000000000).toFixed(3) + ' ns';
  }
  return seconds.toFixed(12) + ' s';
}

function parseRateToHz(rateStr) {
  const num = parseFloat(rateStr);
  const unit = rateStr.replace(/[0-9.]/g, '').toLowerCase();
  if (unit === 'm') return num * 1000000;
  if (unit === 'k') return num * 1000;
  return num;
}

async function toggleLogicCapture() {
  if (_logicIsCapturing) {
    if (_logicIsContinuous) {
      await toggleLogicContinuousCapture();
      return;
    }
    // 停止采集
    $('btnLogicCapture').disabled = true;
    $('btnLogicCapture').textContent = '正在停止...';
    try {
      await ipcRenderer.invoke('logic-stop');
    } catch (err) {
      console.error(err);
    }
    return;
  }

  // 开始采集
  const rateStr = $('logicSampleRate').value;
  const limitType = 'time';
  $('logicLimitType').value = 'time';
  const limitValue = $('logicCaptureTime').value;
  
  const triggerChan = _logicTriggerChannel;
  const triggerEdge = _logicTriggerEdge;
  _logicSampleRate = parseRateToHz(rateStr);

  _logicSampleCount = 0;
  _logicIsCapturing = true;
  _logicIsContinuous = false;
  $('btnLogicCapture').textContent = '停止采集';
  $('btnLogicCapture').style.background = 'var(--danger)';
  $('logicStatusText').textContent = '正在采集数据...';
  $('logicStatusText').style.color = 'var(--warning)';

  const timerLabel = $('logicCaptureTimerLabel');
  if (timerLabel) {
    timerLabel.style.display = 'none';
  }

  try {
    const res = await ipcRenderer.invoke('logic-start', {
      sampleRate: rateStr,
      triggerChannel: triggerChan,
      triggerEdge: triggerEdge,
      limitType: limitType,
      limitValue: limitValue
    });
    
    _logicIsCapturing = false;
    $('btnLogicCapture').disabled = false;
    $('btnLogicCapture').textContent = '启动采集';
    $('btnLogicCapture').style.background = '';

    // 解析 Base64 数据
    const binaryString = atob(res.data);
    const len = binaryString.length;
    let bytes = new Uint8Array(len);
    for (let i = 0; i < len; i++) {
      bytes[i] = binaryString.charCodeAt(i);
    }

    // 清除可能含有的末尾帧标记文字 (FRAME-BEGIN\n 和 FRAME-END\n)
    const frameBegin = [70, 82, 65, 77, 69, 45, 66, 69, 71, 73, 78, 10]; // "FRAME-BEGIN\n"
    const frameEnd = [70, 82, 65, 77, 69, 45, 69, 78, 68, 10]; // "FRAME-END\n"
    const endsWithSeq = (arr, seq) => {
      if (arr.length < seq.length) return false;
      for (let j = 0; j < seq.length; j++) {
        if (arr[arr.length - seq.length + j] !== seq[j]) return false;
      }
      return true;
    };
    if (endsWithSeq(bytes, frameBegin)) {
      bytes = bytes.subarray(0, bytes.length - 12);
    }
    if (endsWithSeq(bytes, frameEnd)) {
      bytes = bytes.subarray(0, bytes.length - 10);
    }
    
    _logicCapturedData = bytes;
    _logicSampleCount = bytes.length; // 实际捕获到的样本数
    
    // 提取跳变沿
    _logicTransitions = extractTransitions(bytes);
    
    // 运行协议解码器
    runLogicDecoders();

    // 隐藏空白提示并重置显示范围
    $('logicEmptyHint').style.display = 'none';
    zoomLogicFit();
    
    $('logicStatusText').textContent = `采集完成 (样本数: ${bytes.length})`;
    $('logicStatusText').style.color = 'var(--success)';
  } catch (err) {
    $('logicStatusText').textContent = '采集失败: ' + err.message;
    $('logicStatusText').style.color = 'var(--danger)';
  } finally {
    _logicIsCapturing = false;
    $('btnLogicCapture').disabled = false;
    $('btnLogicCapture').textContent = '启动采集';
    $('btnLogicCapture').style.background = '';
  }
}

async function toggleLogicContinuousCapture() {
  const btnCont = $('btnLogicContinuous');
  if (_logicIsCapturing) {
    if (btnCont) {
      btnCont.disabled = true;
      btnCont.textContent = '正在停止...';
    }
    try {
      await ipcRenderer.invoke('logic-stop');
    } catch (err) {
      console.error(err);
    }
    return;
  }

  // 开始连续采集
  const rateStr = $('logicSampleRate').value;
  _logicSampleRate = parseRateToHz(rateStr);
  const triggerChan = _logicTriggerChannel;
  const triggerEdge = _logicTriggerEdge;

  _logicCapturedData = null;
  _logicSampleCount = 0;
  _logicIsCapturing = true;
  _logicIsContinuous = true;

  if (btnCont) {
    btnCont.textContent = '暂停';
    btnCont.style.background = 'var(--danger)';
  }
  $('btnLogicCapture').disabled = true;
  $('logicStatusText').textContent = '正在开启连续采集...';
  $('logicStatusText').style.color = 'var(--warning)';

  const timerLabel = $('logicCaptureTimerLabel');
  if (timerLabel) {
    timerLabel.textContent = '已采集: 0.0s';
    timerLabel.style.display = 'block';
  }

  try {
    $('logicLimitType').value = 'continuous';
    await ipcRenderer.invoke('logic-start', {
      sampleRate: rateStr,
      triggerChannel: triggerChan,
      triggerEdge: triggerEdge,
      limitType: 'continuous',
      limitValue: 0
    });
    
    $('logicStatusText').textContent = `连续采集停止 (最终样本数: ${_logicSampleCount})`;
    $('logicStatusText').style.color = 'var(--success)';
  } catch (err) {
    $('logicStatusText').textContent = '连续采集失败: ' + err.message;
    $('logicStatusText').style.color = 'var(--danger)';
  } finally {
    _logicIsCapturing = false;
    _logicIsContinuous = false;
    $('logicLimitType').value = 'time';
    
    if (btnCont) {
      btnCont.disabled = false;
      btnCont.textContent = '连续采样';
      btnCont.style.background = '#0284c7';
    }
    $('btnLogicCapture').disabled = false;
    if (timerLabel) {
      timerLabel.style.display = 'none';
    }
  }
}

function extractTransitions(buffer) {
  const transitions = Array.from({ length: 8 }, () => []);
  const lastStates = new Uint8Array(8);

  if (buffer.length > 0) {
    const firstByte = buffer[0];
    for (let ch = 0; ch < 8; ch++) {
      const state = (firstByte >> ch) & 1;
      transitions[ch].push({ index: 0, state });
      lastStates[ch] = state;
    }
  }

  let lastByte = buffer[0];
  for (let i = 1; i < buffer.length; i++) {
    const byte = buffer[i];
    if (byte !== lastByte) {
      const diff = byte ^ lastByte;
      for (let ch = 0; ch < 8; ch++) {
        if ((diff >> ch) & 1) {
          const state = (byte >> ch) & 1;
          transitions[ch].push({ index: i, state });
          lastStates[ch] = state;
        }
      }
      lastByte = byte;
    }
  }

  // 结尾补充一个跳变，便于渲染边界计算
  for (let ch = 0; ch < 8; ch++) {
    transitions[ch].push({ index: buffer.length - 1, state: lastStates[ch] });
  }

  return transitions;
}

function zoomLogic(factor) {
  if (!_logicCapturedData) return;
  const rect = _logicCanvas.getBoundingClientRect();
  const labelWidth = _logicLabelWidth;
  const waveWidth = rect.width - labelWidth;
  
  const centerSample = _logicScrollOffset + waveWidth * 0.5 * _logicZoom;
  _logicZoom = Math.max(0.001, Math.min(100000, _logicZoom * factor));
  _logicScrollOffset = centerSample - waveWidth * 0.5 * _logicZoom;
  
  const maxScroll = Math.max(0, _logicSampleCount - waveWidth * _logicZoom);
  _logicScrollOffset = Math.max(0, Math.min(maxScroll, _logicScrollOffset));
  renderLogicWaveforms();
}

function zoomLogicFit() {
  if (!_logicCapturedData) return;
  const rect = _logicCanvas.getBoundingClientRect();
  const labelWidth = _logicLabelWidth;
  const waveWidth = rect.width - labelWidth;
  
  _logicZoom = _logicSampleCount / waveWidth;
  _logicScrollOffset = 0;
  renderLogicWaveforms();
}

function clearLogicData() {
  _logicCapturedData = null;
  _logicTransitions = Array.from({ length: 8 }, () => []);
  _logicCursors.a = null;
  _logicCursors.b = null;
  $('logicEmptyHint').style.display = 'flex';
  $('logicTimeText').textContent = '';
  renderLogicWaveforms();
}



function runLogicDecoders() {
  if (!_logicCapturedData) return;

  const decoders = [];

  // 1. Scan for UART RX channels
  for (let ch = 0; ch < 8; ch++) {
    if (_logicEnabledChannels[ch] && _logicChannelProtocols[ch] === 'uart_rx') {
      decoders.push({
        type: 'uart',
        rxCh: ch,
        baudRate: _logicChannelBauds[ch],
        encoding: _logicChannelEncodings[ch],
        format: _logicChannelFormats[ch],
        decodedItems: []
      });
    }
  }

  // 2. Scan for I2C channels
  let i2cSclCh = -1;
  let i2cSdaCh = -1;
  for (let ch = 0; ch < 8; ch++) {
    if (_logicEnabledChannels[ch]) {
      if (_logicChannelProtocols[ch] === 'i2c_scl' && i2cSclCh === -1) i2cSclCh = ch;
      if (_logicChannelProtocols[ch] === 'i2c_sda' && i2cSdaCh === -1) i2cSdaCh = ch;
    }
  }
  if (i2cSclCh !== -1 && i2cSdaCh !== -1) {
    decoders.push({
      type: 'i2c',
      sclCh: i2cSclCh,
      sdaCh: i2cSdaCh,
      format: 'hex',
      decodedItems: []
    });
  }

  // 3. Scan for SPI channels
  let spiCsCh = -1;
  let spiClkCh = -1;
  let spiMosiCh = -1;
  let spiMisoCh = -1;
  for (let ch = 0; ch < 8; ch++) {
    if (_logicEnabledChannels[ch]) {
      if (_logicChannelProtocols[ch] === 'spi_cs' && spiCsCh === -1) spiCsCh = ch;
      if (_logicChannelProtocols[ch] === 'spi_clk' && spiClkCh === -1) spiClkCh = ch;
      if (_logicChannelProtocols[ch] === 'spi_mosi' && spiMosiCh === -1) spiMosiCh = ch;
      if (_logicChannelProtocols[ch] === 'spi_miso' && spiMisoCh === -1) spiMisoCh = ch;
    }
  }
  if (spiCsCh !== -1 && spiClkCh !== -1 && (spiMosiCh !== -1 || spiMisoCh !== -1)) {
    decoders.push({
      type: 'spi',
      csCh: spiCsCh,
      clkCh: spiClkCh,
      mosiCh: spiMosiCh,
      misoCh: spiMisoCh,
      format: 'hex',
      decodedItems: []
    });
  }

  // Run decoders
  decoders.forEach(dec => {
    if (dec.type === 'uart') {
      dec.decodedItems = decodeUART(
        _logicCapturedData,
        dec.rxCh,
        dec.baudRate,
        _logicSampleRate,
        _logicTransitions,
        dec.encoding
      );
    } else if (dec.type === 'i2c') {
      dec.decodedItems = decodeI2C(
        _logicCapturedData,
        dec.sdaCh,
        dec.sclCh,
        _logicSampleRate,
        _logicTransitions
      );
    } else if (dec.type === 'spi') {
      dec.decodedItems = decodeSPI(
        _logicCapturedData,
        dec.csCh,
        dec.clkCh,
        dec.mosiCh,
        dec.misoCh,
        _logicSpiParams.cpol || 0,
        _logicSpiParams.cpha || 0,
        _logicSampleRate,
        _logicTransitions
      );
    }
  });

  _logicDecoders = decoders;
  updateDecodedTable();
}

function updateDecodedTable(searchQuery = '') {
  const tbody = $('logicDecodedTableBody');
  if (!tbody) return;
  tbody.innerHTML = '';

  const rows = [];
  _logicDecoders.forEach(dec => {
    let chanLabel = '';
    if (dec.type === 'uart') chanLabel = `D${dec.rxCh}`;
    else if (dec.type === 'i2c') chanLabel = `D${dec.sdaCh}`;
    else if (dec.type === 'spi') chanLabel = `D${dec.mosiCh !== -1 ? dec.mosiCh : dec.misoCh}`;

    dec.decodedItems.forEach(item => {
      let dataText = item.text || '';
      if (dec.type === 'spi' && item.type === 'data') {
        dataText = `M:${formatDecodedValue(item.mosi, dec.format)} S:${formatDecodedValue(item.miso, dec.format)}`;
      } else if (dec.type === 'i2c' && item.type === 'data') {
        const ackText = item.text.includes('(A)') ? ' (A)' : ' (N)';
        dataText = formatDecodedValue(item.value, dec.format) + ackText;
      } else if (dec.type === 'uart') {
        if (dec.format !== 'ascii') {
          dataText = formatDecodedValue(item.value, dec.format);
        }
      }

      if (searchQuery) {
        if (!dataText.toLowerCase().includes(searchQuery.toLowerCase()) && 
            !chanLabel.toLowerCase().includes(searchQuery.toLowerCase())) {
          return;
        }
      }

      const startMs = (item.startSample / _logicSampleRate) * 1000;
      const durationUs = ((item.endSample - item.startSample) / _logicSampleRate) * 1000000;

      rows.push({
        channel: chanLabel,
        startSample: item.startSample,
        endSample: item.endSample,
        startMs: startMs.toFixed(3),
        durationUs: durationUs.toFixed(1),
        data: dataText
      });
    });
  });

  rows.sort((a, b) => a.startSample - b.startSample);

  rows.forEach(row => {
    const tr = document.createElement('tr');
    tr.style.borderBottom = '1px solid #f1f5f9';
    tr.style.cursor = 'pointer';
    tr.className = 'decoded-row';
    
    tr.addEventListener('mouseenter', () => tr.style.background = '#f1f5f9');
    tr.addEventListener('mouseleave', () => tr.style.background = '');
    
    tr.innerHTML = `
      <td style="padding: 6px 8px; color: #0284c7; font-weight: bold; white-space: nowrap;">${row.channel}</td>
      <td style="padding: 6px 8px; color: #64748b; white-space: nowrap;">${row.startMs}</td>
      <td style="padding: 6px 8px; color: #64748b; white-space: nowrap;">${row.durationUs}</td>
      <td style="padding: 6px 8px; color: #0f172a; font-weight: 500;">${row.data}</td>
    `;

    tr.addEventListener('click', () => {
      const rect = _logicCanvas.getBoundingClientRect();
      const waveWidth = rect.width - _logicLabelWidth; 
      _logicScrollOffset = row.startSample - (waveWidth * _logicZoom) / 2;
      const maxScroll = Math.max(0, _logicSampleCount - waveWidth * _logicZoom);
      _logicScrollOffset = Math.max(0, Math.min(maxScroll, _logicScrollOffset));
      
      _logicCursors.a = row.startSample;
      _logicCursors.b = row.endSample;
      
      renderLogicWaveforms();
    });

    tbody.appendChild(tr);
  });
}

function formatDecodedValue(val, format) {
  if (format === 'dec') {
    return val.toString(10);
  }
  if (format === 'bin') {
    return val.toString(2).padStart(8, '0');
  }
  if (format === 'ascii') {
    if (val === 13) return '\\r';
    if (val === 10) return '\\n';
    if (val === 9) return '\\t';
    return String.fromCharCode(val).match(/^[\x20-\x7E]$/) ? String.fromCharCode(val) : `\\x${val.toString(16).toUpperCase().padStart(2, '0')}`;
  }
  return `0x${val.toString(16).toUpperCase().padStart(2, '0')}`;
}

function combineMultiByteItems(items, encoding) {
  if (!encoding || encoding === 'ascii') return items;
  
  const combined = [];
  let i = 0;
  
  const decoder = new TextDecoder(encoding, { fatal: false });
  
  while (i < items.length) {
    const item = items[i];
    const b = item.value;
    
    let charLen = 1;
    if (encoding === 'utf-8') {
      if (b >= 0xf0 && b <= 0xf7) charLen = 4;
      else if (b >= 0xe0 && b <= 0xef) charLen = 3;
      else if (b >= 0xc0 && b <= 0xdf) charLen = 2;
    } else if (encoding === 'gbk') {
      if (b >= 0x81 && b <= 0xfe) charLen = 2;
    }
    
    if (charLen > 1 && i + charLen <= items.length) {
      let adjacent = true;
      const bitWidth = item.endSample - item.startSample;
      for (let k = 1; k < charLen; k++) {
        const gap = items[i + k].startSample - items[i + k - 1].endSample;
        if (gap > bitWidth * 20) {
          adjacent = false;
          break;
        }
      }
      
      if (adjacent) {
        const bytes = new Uint8Array(charLen);
        for (let k = 0; k < charLen; k++) {
          bytes[k] = items[i + k].value;
        }
        const str = decoder.decode(bytes);
        combined.push({
          startSample: items[i].startSample,
          endSample: items[i + charLen - 1].endSample,
          value: bytes[0],
          text: str
        });
        i += charLen;
        continue;
      }
    }
    
    combined.push({
      ...item,
      text: item.value === 13 ? '\\r' :
            item.value === 10 ? '\\n' :
            item.value === 9 ? '\\t' :
            String.fromCharCode(item.value).match(/^[\x20-\x7E]$/) ? String.fromCharCode(item.value) : `\\x${item.value.toString(16).toUpperCase().padStart(2, '0')}`
    });
    i++;
  }
  
  return combined;
}

function decodeUART(data, rxCh, baudRate, sampleRate, transitions, encoding) {
  const items = [];
  const bitSamples = sampleRate / baudRate;
  let lastProcessedIdx = -1;
  
  const chTransitions = transitions[rxCh] || [];
  for (let t = 0; t < chTransitions.length; t++) {
    const trans = chTransitions[t];
    if (trans.state === 0 && trans.index > lastProcessedIdx) {
      const startIdx = trans.index;
      const middleStart = Math.round(startIdx + bitSamples * 0.5);
      if (middleStart < data.length && ((data[middleStart] >> rxCh) & 1) === 0) {
        let byteVal = 0;
        let valid = true;
        for (let bit = 0; bit < 8; bit++) {
          const sampleIdx = Math.round(startIdx + bitSamples * (1.5 + bit));
          if (sampleIdx >= data.length) {
            valid = false;
            break;
          }
          const bitVal = (data[sampleIdx] >> rxCh) & 1;
          byteVal |= (bitVal << bit);
        }
        
        const stopIdx = Math.round(startIdx + bitSamples * 9.5);
        if (stopIdx < data.length && ((data[stopIdx] >> rxCh) & 1) === 1 && valid) {
          items.push({
            startSample: startIdx,
            endSample: Math.round(startIdx + bitSamples * 10),
            value: byteVal,
            text: byteVal === 13 ? '\\r' :
                  byteVal === 10 ? '\\n' :
                  byteVal === 9 ? '\\t' :
                  String.fromCharCode(byteVal).match(/^[\x20-\x7E]$/) ? String.fromCharCode(byteVal) : `\\x${byteVal.toString(16).toUpperCase().padStart(2, '0')}`
          });
          lastProcessedIdx = Math.round(startIdx + bitSamples * 8.8);
        }
      }
    }
  }
  return combineMultiByteItems(items, encoding);
}

function decodeI2C(data, sdaCh, sclCh, sampleRate, transitions) {
  const items = [];
  const sdaTransitions = transitions[sdaCh] || [];
  const sclTransitions = transitions[sclCh] || [];
  const events = [];
  
  sdaTransitions.forEach(t => events.push({ index: t.index, type: 'sda', state: t.state }));
  sclTransitions.forEach(t => events.push({ index: t.index, type: 'scl', state: t.state }));
  events.sort((a, b) => a.index - b.index);
  
  let inTransaction = false;
  let bitCount = 0;
  let currentByte = 0;
  let startByteSample = 0;
  let lastSda = 1;
  let lastScl = 1;
  
  for (let i = 0; i < events.length; i++) {
    const ev = events[i];
    const idx = ev.index;
    let sda = lastSda;
    let scl = lastScl;
    
    if (ev.type === 'sda') sda = ev.state;
    if (ev.type === 'scl') scl = ev.state;
    
    if (ev.type === 'sda' && ev.state === 0 && scl === 1) {
      inTransaction = true;
      bitCount = 0;
      currentByte = 0;
      items.push({
        startSample: idx - 10,
        endSample: idx + 10,
        type: 'start',
        text: 'S'
      });
    }
    else if (ev.type === 'sda' && ev.state === 1 && scl === 1) {
      if (inTransaction) {
        inTransaction = false;
        items.push({
          startSample: idx - 10,
          endSample: idx + 10,
          type: 'stop',
          text: 'P'
        });
      }
    }
    else if (ev.type === 'scl' && ev.state === 1 && inTransaction) {
      if (bitCount === 0) {
        startByteSample = idx;
      }
      
      if (bitCount < 8) {
        currentByte = (currentByte << 1) | sda;
        bitCount++;
      } else {
        const ack = (sda === 0);
        items.push({
          startSample: startByteSample,
          endSample: idx,
          type: 'data',
          value: currentByte,
          text: `0x${currentByte.toString(16).toUpperCase().padStart(2, '0')} (${ack ? 'A' : 'N'})`
        });
        bitCount = 0;
        currentByte = 0;
      }
    }
    
    lastSda = sda;
    lastScl = scl;
  }
  return items;
}

function decodeSPI(data, csCh, clkCh, mosiCh, misoCh, cpol, cpha, sampleRate, transitions) {
  const items = [];
  const csTrans = transitions[csCh] || [];
  const clkTrans = transitions[clkCh] || [];
  const events = [];
  
  csTrans.forEach(t => events.push({ index: t.index, type: 'cs', state: t.state }));
  clkTrans.forEach(t => events.push({ index: t.index, type: 'clk', state: t.state }));
  events.sort((a, b) => a.index - b.index);
  
  let cs = 1;
  let clk = cpol;
  let bitCount = 0;
  let mosiByte = 0;
  let misoByte = 0;
  let startByteSample = 0;
  
  for (let i = 0; i < events.length; i++) {
    const ev = events[i];
    const idx = ev.index;
    
    if (ev.type === 'cs') {
      cs = ev.state;
      if (cs === 1) {
        bitCount = 0;
      }
    } else if (ev.type === 'clk') {
      clk = ev.state;
      if (cs === 0) {
        const activeEdge = (cpol === 0) ? (clk === 1) : (clk === 0);
        if (activeEdge) {
          if (bitCount === 0) {
            startByteSample = idx;
          }
          
          const mosiVal = (data[idx] >> mosiCh) & 1;
          const misoVal = (data[idx] >> misoCh) & 1;
          
          mosiByte = (mosiByte << 1) | mosiVal;
          misoByte = (misoByte << 1) | misoVal;
          bitCount++;
          
          if (bitCount === 8) {
            items.push({
              startSample: startByteSample,
              endSample: idx,
              type: 'data',
              mosi: mosiByte,
              miso: misoByte,
              text: `M:${String.fromCharCode(mosiByte).match(/^[\x20-\x7E]$/) ? String.fromCharCode(mosiByte) : '0x' + mosiByte.toString(16).toUpperCase().padStart(2, '0')} S:${String.fromCharCode(misoByte).match(/^[\x20-\x7E]$/) ? String.fromCharCode(misoByte) : '0x' + misoByte.toString(16).toUpperCase().padStart(2, '0')}`
            });
            bitCount = 0;
            mosiByte = 0;
            misoByte = 0;
          }
        }
      }
    }
  }
  return items;
}

function renderLogicWaveforms() {
  if (!_logicCanvas || !_logicCtx) return;

  const width = _logicCanvas.width / (window.devicePixelRatio || 1);
  const height = _logicCanvas.height / (window.devicePixelRatio || 1);
  const ctx = _logicCtx;

  ctx.fillStyle = '#ffffff';
  ctx.fillRect(0, 0, width, height);

  const rulerHeight = 35;
  const labelWidth = _logicLabelWidth;

  // 渲染 HTML 通道标签卡片
  renderChannelLabels();

  // 绘制左侧边栏底色以防穿透
  ctx.fillStyle = '#f3f4f6';
  ctx.fillRect(0, 0, labelWidth, height);
  ctx.strokeStyle = '#d1d5db';
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  ctx.moveTo(labelWidth, 0);
  ctx.lineTo(labelWidth, height);
  ctx.stroke();

  // 绘制顶部标尺背景
  ctx.fillStyle = '#f3f4f6';
  ctx.fillRect(0, 0, width, rulerHeight);

  if (!_logicCapturedData) return;

  const waveWidth = width - labelWidth;
  const tracksHeight = height - rulerHeight;

  const activeChannels = [];
  for (let ch = 0; ch < 8; ch++) {
    if (_logicEnabledChannels[ch]) {
      activeChannels.push(ch);
    }
  }
  if (activeChannels.length === 0) return;
  const trackHeight = tracksHeight / activeChannels.length;

  const minPixelsPerGrid = 80;
  const minSamplesPerGrid = minPixelsPerGrid * _logicZoom;
  const minTimePerGrid = minSamplesPerGrid / _logicSampleRate;

  const timeSteps = [
    1e-9, 2e-9, 5e-9, 10e-9, 20e-9, 50e-9, 100e-9, 200e-9, 500e-9,
    1e-6, 2e-6, 5e-6, 10e-6, 20e-6, 50e-6, 100e-6, 200e-6, 500e-6,
    1e-3, 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3, 200e-3, 500e-3,
    1.0, 2.0, 5.0, 10.0, 30.0, 60.0
  ];
  let timeStep = timeSteps[timeSteps.length - 1];
  for (let i = 0; i < timeSteps.length; i++) {
    if (timeSteps[i] >= minTimePerGrid) {
      timeStep = timeSteps[i];
      break;
    }
  }

  const gridSamples = timeStep * _logicSampleRate;
  const firstGridSample = Math.ceil(_logicScrollOffset / gridSamples) * gridSamples;
  const lastGridSample = _logicScrollOffset + waveWidth * _logicZoom;

  ctx.strokeStyle = '#f0f0f0';
  ctx.lineWidth = 1;
  ctx.fillStyle = '#4b5563';
  ctx.font = '10px Consolas, monospace';
  ctx.textAlign = 'center';

  const firstGridTime = firstGridSample / _logicSampleRate;
  for (let s = firstGridSample; s <= lastGridSample; s += gridSamples) {
    const x = labelWidth + (s - _logicScrollOffset) / _logicZoom;
    
    ctx.beginPath();
    ctx.moveTo(x, rulerHeight);
    ctx.lineTo(x, height);
    ctx.stroke();

    ctx.beginPath();
    ctx.moveTo(x, rulerHeight - 6);
    ctx.lineTo(x, rulerHeight);
    ctx.strokeStyle = '#cccccc';
    ctx.stroke();

    const timeVal = s / _logicSampleRate;
    let labelText = '';
    if (s === firstGridSample) {
      labelText = formatTime(timeVal);
    } else {
      const relTime = timeVal - firstGridTime;
      labelText = '+' + formatTime(relTime);
    }
    ctx.fillText(labelText, x, rulerHeight - 10);
    ctx.strokeStyle = '#f0f0f0';
  }

  ctx.strokeStyle = '#e5e7eb';
  for (let idx = 0; idx <= activeChannels.length; idx++) {
    ctx.beginPath();
    ctx.moveTo(0, rulerHeight + trackHeight * idx);
    ctx.lineTo(width, rulerHeight + trackHeight * idx);
    ctx.stroke();
  }

  activeChannels.forEach((ch, idx) => {
    const yCenter = rulerHeight + trackHeight * (idx + 0.5);
    const waveHeight = trackHeight * 0.28;
    const yHigh = yCenter - waveHeight;
    const yLow = yCenter + waveHeight;

    const transitions = _logicTransitions[ch] || [];
    if (transitions.length === 0) return;

    ctx.strokeStyle = '#1f2937';
    ctx.lineWidth = 1.5;
    ctx.beginPath();

    let startIdx = 0;
    for (let i = 0; i < transitions.length; i++) {
      if (transitions[i].index > _logicScrollOffset) {
        startIdx = Math.max(0, i - 1);
        break;
      }
    }

    let prevX = labelWidth;
    let prevState = transitions[startIdx].state;
    let prevY = prevState === 1 ? yHigh : yLow;

    ctx.moveTo(prevX, prevY);

    for (let i = startIdx; i < transitions.length; i++) {
      const trans = transitions[i];
      let x = labelWidth + (trans.index - _logicScrollOffset) / _logicZoom;

      if (x < labelWidth) x = labelWidth;
      if (x > width) x = width;

      const currY = trans.state === 1 ? yHigh : yLow;

      ctx.lineTo(x, prevY);
      ctx.lineTo(x, currY);

      prevX = x;
      prevY = currY;

      if (x >= width) break;
    }

    if (prevX < width) {
      ctx.lineTo(width, prevY);
    }
    ctx.stroke();

    // 绘制采样点 (放大到一定程度时可见)
    if (_logicZoom < 0.25) {
      ctx.fillStyle = '#ef4444';
      const startSample = Math.max(0, Math.floor(_logicScrollOffset));
      const endSample = Math.min(_logicSampleCount - 1, Math.ceil(_logicScrollOffset + waveWidth * _logicZoom));
      for (let s = startSample; s <= endSample; s++) {
        const x = labelWidth + (s - _logicScrollOffset) / _logicZoom;
        const byte = _logicCapturedData[s];
        const bitVal = (byte >> ch) & 1;
        const y = bitVal === 1 ? yHigh : yLow;
        ctx.beginPath();
        ctx.arc(x, y, 2, 0, 2 * Math.PI);
        ctx.fill();
      }
    }

    _logicDecoders.forEach(dec => {
      let targetCh = -1;
      if (dec.type === 'uart' && dec.rxCh === ch) targetCh = ch;
      else if (dec.type === 'i2c' && dec.sdaCh === ch) targetCh = ch;
      else if (dec.type === 'spi' && (dec.mosiCh === ch || (dec.mosiCh === -1 && dec.misoCh === ch))) targetCh = ch;

      if (targetCh !== ch) return;

      dec.decodedItems.forEach(item => {
        if (item.endSample < _logicScrollOffset || item.startSample > _logicScrollOffset + waveWidth * _logicZoom) {
          return;
        }

        const xStart = labelWidth + (item.startSample - _logicScrollOffset) / _logicZoom;
        const xEnd = labelWidth + (item.endSample - _logicScrollOffset) / _logicZoom;
        const clStart = Math.max(labelWidth, xStart);
        const clEnd = Math.min(width, xEnd);

        if (clEnd - clStart < 4) return;

        ctx.fillStyle = dec.type === 'i2c' && item.type === 'start' ? '#e91e63' :
                        dec.type === 'i2c' && item.type === 'stop' ? '#f44336' :
                        dec.type === 'uart' ? '#ff7675' :
                        dec.type === 'spi' ? '#54a0ff' : '#10b981';
        ctx.strokeStyle = dec.type === 'i2c' && (item.type === 'start' || item.type === 'stop') ? '#d01c60' :
                          dec.type === 'uart' ? '#e55039' :
                          dec.type === 'spi' ? '#2e86de' : '#059669';
        ctx.lineWidth = 1;

        ctx.beginPath();
        const r = 4;
        ctx.moveTo(clStart + r, yCenter - 10);
        ctx.lineTo(clEnd - r, yCenter - 10);
        ctx.arcTo(clEnd, yCenter - 10, clEnd, yCenter + 10, r);
        ctx.lineTo(clEnd, yCenter + 10);
        ctx.arcTo(clEnd, yCenter + 10, clStart, yCenter + 10, r);
        ctx.lineTo(clStart + r, yCenter + 10);
        ctx.arcTo(clStart, yCenter + 10, clStart, yCenter - 10, r);
        ctx.closePath();
        ctx.fill();
        ctx.stroke();

        if (clEnd - clStart > 20) {
          ctx.fillStyle = '#ffffff';
          ctx.font = '10px Consolas, monospace';
          ctx.textAlign = 'center';
          ctx.textBaseline = 'middle';
          
          let displayText = item.text;
          if (dec.type === 'uart') {
            if (dec.format !== 'ascii') {
              displayText = formatDecodedValue(item.value, dec.format);
            }
          } else if (dec.type === 'i2c' && item.type === 'data') {
            const ackText = item.text.includes('(A)') ? ' (A)' : ' (N)';
            displayText = formatDecodedValue(item.value, dec.format) + ackText;
          } else if (dec.type === 'spi' && item.type === 'data') {
            displayText = `M:${formatDecodedValue(item.mosi, dec.format)} S:${formatDecodedValue(item.miso, dec.format)}`;
          }
          ctx.fillText(displayText, (clStart + clEnd) / 2, yCenter);
        }
      });
    });
  });

  const drawCursor = (sampleIdx, label, color) => {
    if (sampleIdx === null || sampleIdx < _logicScrollOffset || sampleIdx > _logicScrollOffset + waveWidth * _logicZoom) return;

    const x = labelWidth + (sampleIdx - _logicScrollOffset) / _logicZoom;
    ctx.strokeStyle = color;
    ctx.lineWidth = 1.5;
    ctx.setLineDash([4, 3]);
    ctx.beginPath();
    ctx.moveTo(x, rulerHeight);
    ctx.lineTo(x, height);
    ctx.stroke();
    ctx.setLineDash([]);

    ctx.fillStyle = color;
    ctx.fillRect(x - 8, 2, 16, 14);
    ctx.fillStyle = '#ffffff';
    ctx.font = 'bold 10px Consolas, monospace';
    ctx.textAlign = 'center';
    ctx.textBaseline = 'top';
    ctx.fillText(label, x, 3);
  };

  drawCursor(_logicCursors.a, 'A', '#ffab40');
  drawCursor(_logicCursors.b, 'B', '#00e676');

  if (_logicCursors.a !== null && _logicCursors.b !== null) {
    const dt = Math.abs(_logicCursors.a - _logicCursors.b) / _logicSampleRate;
    const freq = dt > 0 ? (1 / dt) : 0;

    let freqStr = '';
    if (freq >= 1000000) freqStr = ` (${(freq / 1000000).toFixed(3)} MHz)`;
    else if (freq >= 1000) freqStr = ` (${(freq / 1000).toFixed(3)} kHz)`;
    else if (freq > 0) freqStr = ` (${freq.toFixed(1)} Hz)`;

    $('logicTimeText').textContent = `A-B 时间差: ${formatTime(dt)}${freqStr}`;
  } else {
    $('logicTimeText').textContent = '';
  }

  // 绘制鼠标悬停处的电平高亮、双向箭头和详细 Tooltip 信息
  if (_logicMouseX >= labelWidth && _logicMouseX <= width && _logicMouseY >= rulerHeight && _logicMouseY <= height) {
    const mouseSample = _logicScrollOffset + (_logicMouseX - labelWidth) * _logicZoom;
    const hoverChIdx = Math.floor((_logicMouseY - rulerHeight) / trackHeight);
    if (hoverChIdx >= 0 && hoverChIdx < activeChannels.length) {
      const ch = activeChannels[hoverChIdx];
      const transitions = _logicTransitions[ch] || [];
      
      let tIdx = -1;
      for (let i = 0; i < transitions.length - 1; i++) {
        if (transitions[i].index <= mouseSample && transitions[i+1].index > mouseSample) {
          tIdx = i;
          break;
        }
      }
      
      if (tIdx !== -1) {
        const startSample = transitions[tIdx].index;
        const endSample = transitions[tIdx+1].index;
        const state = transitions[tIdx].state;
        
        const xStart = labelWidth + (startSample - _logicScrollOffset) / _logicZoom;
        const xEnd = labelWidth + (endSample - _logicScrollOffset) / _logicZoom;
        const clStart = Math.max(labelWidth, xStart);
        const clEnd = Math.min(width, xEnd);
        
        const yChanTop = rulerHeight + trackHeight * hoverChIdx;
        const yChanBottom = yChanTop + trackHeight;
        
        // 1. 绘制高亮背景
        ctx.fillStyle = 'rgba(14, 165, 233, 0.12)';
        ctx.fillRect(clStart, yChanTop, clEnd - clStart, trackHeight);
        
        // 2. 绘制垂直边界虚线
        ctx.strokeStyle = '#0ea5e9';
        ctx.lineWidth = 1.2;
        ctx.setLineDash([3, 3]);
        if (xStart >= labelWidth && xStart <= width) {
          ctx.beginPath();
          ctx.moveTo(xStart, yChanTop);
          ctx.lineTo(xStart, yChanBottom);
          ctx.stroke();
        }
        if (xEnd >= labelWidth && xEnd <= width) {
          ctx.beginPath();
          ctx.moveTo(xEnd, yChanTop);
          ctx.lineTo(xEnd, yChanBottom);
          ctx.stroke();
        }
        ctx.setLineDash([]);
        
        // 3. 绘制双向箭头
        const yArrow = yChanTop + trackHeight * 0.85;
        ctx.strokeStyle = '#0ea5e9';
        ctx.lineWidth = 1.2;
        ctx.beginPath();
        ctx.moveTo(clStart, yArrow);
        ctx.lineTo(clEnd, yArrow);
        ctx.stroke();
        
        if (clEnd - clStart > 12) {
          if (xStart >= labelWidth) {
            ctx.beginPath();
            ctx.moveTo(xStart, yArrow);
            ctx.lineTo(xStart + 5, yArrow - 3);
            ctx.lineTo(xStart + 5, yArrow + 3);
            ctx.closePath();
            ctx.fillStyle = '#0ea5e9';
            ctx.fill();
          }
          if (xEnd <= width) {
            ctx.beginPath();
            ctx.moveTo(xEnd, yArrow);
            ctx.lineTo(xEnd - 5, yArrow - 3);
            ctx.lineTo(xEnd - 5, yArrow + 3);
            ctx.closePath();
            ctx.fillStyle = '#0ea5e9';
            ctx.fill();
          }
        }
        
        // 4. 计算 tooltip 内容
        const duration = (endSample - startSample) / _logicSampleRate;
        const timeToNext = (endSample - mouseSample) / _logicSampleRate;
        
        let sameLevelSample = null;
        if (tIdx + 2 < transitions.length) {
          sameLevelSample = transitions[tIdx + 2].index;
        }
        const timeToSame = sameLevelSample !== null ? (sameLevelSample - mouseSample) / _logicSampleRate : null;
        
        let freqStr = 'N/A';
        let dutyStr = 'N/A';
        if (tIdx + 2 < transitions.length) {
          const nextSegmentLen = transitions[tIdx + 2].index - endSample;
          const cycleSamples = (endSample - startSample) + nextSegmentLen;
          if (cycleSamples > 0) {
            const freq = _logicSampleRate / cycleSamples;
            if (freq >= 1000000) freqStr = `${(freq / 1000000).toFixed(2)} MHz`;
            else if (freq >= 1000) freqStr = `${(freq / 1000).toFixed(2)} kHz`;
            else freqStr = `${freq.toFixed(1)} Hz`;
            
            const highSamples = state === 1 ? (endSample - startSample) : nextSegmentLen;
            dutyStr = `${((highSamples / cycleSamples) * 100).toFixed(1)}%`;
          }
        }
        
        // 绘制 Tooltip 悬浮框
        const lines = [
          `通道: D${ch}`,
          `电平: ${state === 1 ? '高 (1)' : '低 (0)'}`,
          `宽度: ${formatTime(duration)}`,
          `到下一次切换: ${formatTime(timeToNext)}`,
          `到下一次同电平: ${timeToSame !== null ? formatTime(timeToSame) : 'N/A'}`,
          `估算频率: ${freqStr}`,
          `占空比: ${dutyStr}`
        ];
        
        const tipWidth = 175;
        const tipHeight = lines.length * 15 + 12;
        let tipX = _logicMouseX + 15;
        let tipY = _logicMouseY + 15;
        
        if (tipX + tipWidth > width) {
          tipX = _logicMouseX - tipWidth - 10;
        }
        if (tipY + tipHeight > height) {
          tipY = height - tipHeight - 10;
        }
        
        ctx.fillStyle = 'rgba(15, 23, 42, 0.92)';
        ctx.strokeStyle = '#475569';
        ctx.lineWidth = 1;
        ctx.beginPath();
        const radius = 5;
        ctx.moveTo(tipX + radius, tipY);
        ctx.arcTo(tipX + tipWidth, tipY, tipX + tipWidth, tipY + tipHeight, radius);
        ctx.arcTo(tipX + tipWidth, tipY + tipHeight, tipX, tipY + tipHeight, radius);
        ctx.arcTo(tipX, tipY + tipHeight, tipX, tipY, radius);
        ctx.arcTo(tipX, tipY, tipX + tipWidth, tipY, radius);
        ctx.closePath();
        ctx.fill();
        ctx.stroke();
        
        ctx.fillStyle = '#f8fafc';
        ctx.font = '11px Consolas, sans-serif';
        ctx.textAlign = 'left';
        ctx.textBaseline = 'top';
        lines.forEach((lineText, lIdx) => {
          ctx.fillText(lineText, tipX + 8, tipY + 6 + lIdx * 15);
        });
      }
    }
  }
}

function exportLogicCSV() {
  if (!_logicCapturedData) {
    alert('没有可导出的波形数据');
    return;
  }

  let csvContent = 'SampleIndex,Time(s),D0,D1,D2,D3,D4,D5,D6,D7\n';
  const len = _logicCapturedData.length;
  const maxLines = 100000;
  const step = Math.ceil(len / maxLines);
  
  for (let i = 0; i < len; i += step) {
    const time = i / _logicSampleRate;
    const byte = _logicCapturedData[i];
    const bits = [];
    for (let ch = 0; ch < 8; ch++) {
      bits.push((byte >> ch) & 1);
    }
    csvContent += `${i},${time.toFixed(8)},${bits.join(',')}\n`;
  }

  const blob = new Blob([csvContent], { type: 'text/csv;charset=utf-8;' });
  const url = URL.createObjectURL(blob);
  const link = document.createElement('a');
  link.setAttribute('href', url);
  link.setAttribute('download', `LBView_Logic_${Date.now()}.csv`);
  link.style.visibility = 'hidden';
  document.body.appendChild(link);
  link.click();
  document.body.removeChild(link);
}

