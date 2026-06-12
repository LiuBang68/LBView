// ====== 初始化 ======
document.addEventListener('DOMContentLoaded', () => {
  initSerialBridge();
  initUIEvents();
  refreshPorts();
  loadPresets();
  startRateCounter();
  loadTheme();
  initBundledDriverPaths();
  initResizableLayout();
  // 创建第一个串口实例
  addSerialInstance();
  initLogicAnalyzer();
});

async function initBundledDriverPaths() {
  try {
    const info = await ipcRenderer.invoke('jlink-info');
    if (info?.dllPath) {
      if ($('rttDllPath')) $('rttDllPath').value = info.dllPath;
      if ($('freertosDllPath')) $('freertosDllPath').value = info.dllPath;
    }
  } catch (error) {
    console.warn('读取内置 J-Link 路径失败:', error);
  }
}

// ====== UI 事件 ======
function initUIEvents() {
  $('portSelect').addEventListener('pointerdown', () => {
    const inst = getCurrentSerial();
    if (!inst || !inst.isConnected) refreshPorts();
  });
  $('portSelect').addEventListener('change', () => {
    const inst = getCurrentSerial();
    if (inst) {
      inst.port = state.availablePorts.find(port => port.path === $('portSelect').value) || null;
      // 更新tab名称：串口几 (COM几)
      const tab = document.querySelector(`.serial-tab[data-id="${inst.id}"]`);
      if (tab) {
        const nameSpan = tab.querySelector('.tab-name');
        if (nameSpan) {
          const portName = inst.port ? inst.port.path : '';
          nameSpan.textContent = portName ? `串口${inst.id} (${portName})` : `串口${inst.id}`;
        }
      }
    }
  });
  $('rxHexMode').addEventListener('change', renderDisplayRecords);
  $('rxTimestamp').addEventListener('change', renderDisplayRecords);
  $('textEncoding').addEventListener('change', renderDisplayRecords);
  $('btnConnect').addEventListener('click', toggleConnection);
  $('baudRate').addEventListener('change', () => {
    $('customBaudRate').style.display = $('baudRate').value === 'custom' ? 'block' : 'none';
  });
  $('btnStartTimed').addEventListener('click', startTimedSend);
  $('btnStopTimed').addEventListener('click', stopTimedSend);
  $('btnAddPreset').addEventListener('click', addPreset);
  $('btnClearRx').addEventListener('click', clearReceive);
  $('btnSaveData').addEventListener('click', saveReceivedData);
  $('btnAddSerial').addEventListener('click', addSerialInstance);
  $('btnRttConnect').addEventListener('click', toggleRtt);
  $('btnRttClear').addEventListener('click', () => {
    const key = _rttActiveChannel;
    const container = $('rttChDisplay' + key);
    if (container) container.innerHTML = '';
    if (_rttChannelData[key]) _rttChannelData[key].records = [];
  });
  $('btnRttClearAll').addEventListener('click', () => {
    // 清除所有通道display + ALL display
    const allDisplay = $('rttChDisplayAll');
    if (allDisplay) allDisplay.innerHTML = '';
    Object.keys(_rttChannelData).forEach(ch => {
      const container = $('rttChDisplay' + ch);
      if (container) container.innerHTML = '';
      _rttChannelData[ch].records = [];
    });
  });
  $('btnFreertosClear').addEventListener('click', clearFreertosData);
  $('btnFreertosEventAuto').addEventListener('click', () => toggleFreertosFollow('eventAutoScroll'));
  $('btnFreertosTimelineFollow').addEventListener('click', () => toggleFreertosFollow('timelineFollow'));
  $('btnFreertosCpuFollow').addEventListener('click', () => toggleFreertosFollow('cpuFollow'));
  initFreertosCanvasInteraction('freertosTimelineCanvas', 'timeline');
  initFreertosCanvasInteraction('freertosCpuCanvas', 'cpu');
  $('freertosContextTable').addEventListener('change', e => {
    const input = e.target.closest('.sv-color-picker');
    if (!input) return;
    setFreertosTaskColor(input.dataset.taskKey, input.value);
  });
  $('freertosContextTable').addEventListener('input', e => {
    const input = e.target.closest('.sv-color-picker');
    if (!input) return;
    setFreertosTaskColor(input.dataset.taskKey, input.value);
  });
  $('btnFreertosConnect').addEventListener('click', () => {
    if (_rttConnected) {
      // 断开
      stopRtt();
      _freertosMode = false;
      $('btnFreertosConnect').textContent = '连接J-Link';
      $('btnFreertosConnect').className = 'btn-primary';
    } else {
      // 连接
      _freertosMode = true; // 标记为FreeRTOS模式
      const config = {
        dllPath: $('freertosDllPath').value.trim(),
        device: $('freertosDevice').value.trim(),
        interface: $('freertosInterface').value,
        speed: parseInt($('freertosSpeed').value) || 4000,
        channels: [1], // 当前固件默认动态分配 SysView，一般会落到 CH1
        autoDetect: false,
        systemView: true,
        systemViewChannel: 1,
        searchStart: $('freertosSearchStart').value.trim() || '0x20000000',
        searchSize: $('freertosSearchSize').value.trim() || '0x10000'
      };
      _freertosSysviewChannel = config.systemViewChannel;
      _freertosData = createFreertosState(parseInt($('freertosCpuFreq').value) || 72000000, false, getFreertosViewOptions());
      _sysviewBuffer = new Uint8Array(0);
      _sysviewTimestamp = 0;
      updateFreertosUI();
      $('freertosStatus').textContent = '正在连接...';
      $('freertosStatus').style.color = 'var(--text-secondary)';
      $('btnFreertosConnect').textContent = '正在连接...';
      console.log('[FreeRTOS] 开始连接J-Link，配置:', config);
      ipcRenderer.invoke('rtt-start', config).then(() => {
        console.log('[FreeRTOS] RTT启动成功');
        setRttState(true);
        $('btnFreertosConnect').textContent = '断开J-Link';
        $('btnFreertosConnect').className = 'btn-small';
        $('freertosStatus').textContent = '已连接，等待数据...（确保目标芯片正在独立运行，未被其他调试器暂停）';
        $('freertosStatus').style.color = 'var(--success)';
      }).catch(err => {
        console.error('[FreeRTOS] RTT启动失败:', err);
        _freertosMode = false;
        $('freertosStatus').textContent = '连接失败: ' + err.message;
        $('freertosStatus').style.color = 'var(--danger)';
        $('btnFreertosConnect').textContent = '连接J-Link';
        $('btnFreertosConnect').className = 'btn-primary';
        // 弹窗显示详细错误
        alert('连接J-Link失败:\n\n' + err.message + '\n\n请检查:\n1. J-Link是否连接\n2. 目标芯片是否供电\n3. 芯片型号是否正确\n4. JLinkARM.dll路径是否正确');
      });
    }
  });
  $('btnFreertosPause').addEventListener('click', () => {
    // 暂停/继续采集
    _freertosData.paused = !_freertosData.paused;
    $('btnFreertosPause').textContent = _freertosData.paused ? '继续采集' : '暂停采集';
  });
  $('rttEncoding').addEventListener('change', renderRttRecords);
  $('btnClearProtocol').addEventListener('click', () => {
    $('protocolDisplay').innerHTML = '';
    state.protocolBuffer = new Uint8Array(0);
  });
  $('protocolFormat').addEventListener('change', () => {
    if ($('protocolFormat').value !== 'custom') applyModbusConfig($('protocolFormat').value);
  });
  $('btnApplyProtocol').addEventListener('click', applyProtocolConfig);
  $('btnSend').addEventListener('click', sendData);
  $('txInput').addEventListener('keydown', e => { if (e.key === 'Enter' && e.ctrlKey) sendData(); });
  $('btnSendFile').addEventListener('click', sendFile);
  $('btnClearTx').addEventListener('click', () => { $('txInput').value = ''; });
  $('historySelect').addEventListener('change', () => { if ($('historySelect').value) $('txInput').value = $('historySelect').value; });
  $('btnLang').addEventListener('click', () => i18n.toggleLang());
  $('btnTheme').addEventListener('click', toggleTheme);
  document.querySelectorAll('.tab').forEach(tab => {
    tab.addEventListener('click', () => {
      document.querySelectorAll('.tab').forEach(t => t.classList.remove('active'));
      document.querySelectorAll('.tab-content').forEach(c => c.classList.remove('active'));
      tab.classList.add('active');
      document.getElementById('tab-' + tab.getAttribute('data-tab')).classList.add('active');
      // 切换左侧面板
      const panelId = tab.getAttribute('data-panel');
      document.querySelectorAll('.panel-section').forEach(p => p.style.display = 'none');
      if (panelId) {
        const panel = document.getElementById(panelId);
        if (panel) panel.style.display = '';
      }
      // 控制发送框显示（只在串口和RTT页面显示）
      const tabName = tab.getAttribute('data-tab');
      const sendArea = $('sendArea');
      if (tabName === 'receive' || tabName === 'rtt') {
        sendArea.style.display = '';
      } else {
        sendArea.style.display = 'none';
      }
      if (tabName === 'freertos') {
        const container = document.querySelector('.freertos-container');
        if (container) applyFreertosPanelHeights(container, getFreertosPanelHeights(container));
        scheduleFreertosRender();
      }
      if (tabName === 'logic') {
        resizeLogicCanvas();
      }
    });
  });
  $('fileInput').addEventListener('change', handleFileSelect);

  // 可搜索下拉框初始化
  initSearchSelect('rttDeviceSelect', [
    'STM32F103C6','STM32F103C8','STM32F103CB','STM32F103R8','STM32F103RB','STM32F103RC','STM32F103RD','STM32F103RE',
    'STM32F103VC','STM32F103VE','STM32F103ZC','STM32F103ZE',
    'STM32F105RC','STM32F107VC',
    'STM32F205RC','STM32F205RE','STM32F207VC','STM32F207VE','STM32F207IC','STM32F207IE',
    'STM32F401CC','STM32F401CE','STM32F405RG','STM32F407VG','STM32F407VE','STM32F407ZG','STM32F407ZE','STM32F407IG',
    'STM32F411CE','STM32F411RE','STM32F427VI','STM32F429IG','STM32F429ZI','STM32F446RC','STM32F446RE','STM32F469NI',
    'STM32F722RE','STM32F746NG','STM32F767IG','STM32F767VI',
    'STM32G070RB','STM32G071RB','STM32G0B1RE',
    'STM32G431RB','STM32G474RE','STM32G491RE',
    'STM32H723VG','STM32H743VI','STM32H743ZI','STM32H750VB','STM32H750XB',
    'STM32L051C8','STM32L072RB','STM32L152RC','STM32L152RE','STM32L432KC','STM32L476RG','STM32L496VG',
    'STM32WB55RG','STM32WB55CE','STM32WL55JC',
    'GD32F103C8','GD32F103CB','GD32F103RC','GD32F103RE','GD32F407VE','GD32F450VI','GD32E230C8',
    'CH32V103C8','CH32V203C8','CH32V307VC','CH32F103C8',
    'MM32F103C8','MM32F3277',
    'ESP32','ESP32-C3','ESP32-S3','ESP32-C6',
    'nRF52832','nRF52840',
    'RP2040',
    'AT32F403ACGU7','AT32F403ARGT7','AT32F413RCU7','AT32F415RCT7','AT32F421C8T7','AT32F435CGU7','AT32F437ZMT7'
  ]);
  initSearchSelect('rttSpeedSelect', ['100','200','500','1000','2000','4000','5000','8000','10000','12000','15000','20000','25000','30000','40000','50000']);

  // 通道标签点击切换
  document.querySelectorAll('.ch-tag').forEach(tag => {
    tag.addEventListener('click', () => {
      if (tag.classList.contains('disabled')) return;
      if (tag.dataset.ch === 'all') {
        // ALL: 只切换自身，不联动其他通道
        tag.classList.toggle('active');
      } else {
        tag.classList.toggle('active');
        // 取消ALL状态（手动选通道时ALL不再激活）
        const allTag = document.querySelector('.ch-tag-all');
        if (allTag) allTag.classList.remove('active');
      }
    });
  });
}

