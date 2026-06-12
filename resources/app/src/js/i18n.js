// ====== i18n 国际化 ======
const i18n = {
  currentLang: 'zh',
  translations: {
    zh: {
      portConfig:'串口配置', port:'串口', selectPort:'请选择串口', refresh:'刷新',
      baudRate:'波特率', custom:'自定义', dataBits:'数据位',
      stopBits:'停止位', parity:'校验位', flowControl:'流控', openPort:'打开串口',
      closePort:'关闭串口', connected:'已连接', disconnected:'未连接', timedSend:'定时发送',
      interval:'间隔(ms)', start:'启动', stop:'停止', presetCmds:'预设指令',
      receive:'接收区', protocol:'协议解析', rtt:'RTT打印', hexDisplay:'HEX显示',
      timestamp:'时间戳', autoScroll:'自动滚动', clear:'清空', saveData:'保存数据',
      pause:'暂停', channel:'通道', frameFormat:'帧格式', customProtocol:'自定义',
      config:'配置', frameHeader:'帧头', frameTail:'帧尾', lengthPos:'长度位置',
      lengthBytes:'长度字节数', crcCheck:'CRC校验', apply:'应用', hexSend:'HEX发送',
      addNewline:'追加换行', sendFile:'发送文件', send:'发送', sendHistory:'发送历史',
      selectHistory:'选择历史记录', noPort:'请先选择串口', invalidHex:'无效的HEX格式',
      dataSaved:'数据已保存', fileSent:'文件发送完成', fileSendFail:'文件发送失败',
      sendingFile:'正在发送文件...', rx:'收', tx:'发', data:'数据', length:'长度',
      parsed:'解析结果', slaveAddr:'从站地址', funcCode:'功能码',
      portOpened:'串口已打开', portClosed:'串口已关闭', portError:'串口错误',
      displayOptions:'显示选项', encoding:'编码', addSerial:'添加串口', noSerial:'未选择串口',
      svEvents:'事件列表', svEventCount:'事件', svSwitchCount:'切换', svRunTime:'运行',
      svAutoScrollOn:'自动滚动: 开', svAutoScrollOff:'自动滚动: 关',
      svFollowOn:'自动跟随: 开', svFollowOff:'自动跟随: 关',
      svTime:'时间', svContext:'上下文', svEvent:'事件', svResource:'资源', svDetail:'详情',
      svTimeline:'时间轴', svCpuLoad:'CPU占用', svContextPanel:'任务详情',
      svWaitData:'等待 SystemView 数据...', svWaitSegments:'等待运行片段...',
      svTaskCount:'任务数', svName:'名称', svType:'类型', svCore:'核心', svStack:'栈信息',
      svStackBase:'栈地址', svStackTotal:'总栈', svStackRemain:'剩余栈', svStackPeak:'最高占用',
      svActivations:'激活次数', svTotalRun:'总运行时间', svLastRun:'最近运行',
      svMinRun:'最短运行', svMaxRun:'最长运行',
      svSmartFocus:'智能聚焦最近任务', svFollowFrozen:'已暂停跟随', svNonIdleLoad:'最近窗口内的非空闲占用',
      svEvtTraceStart:'开始采集', svEvtTraceStop:'停止采集', svEvtSystemDesc:'系统描述',
      svEvtTaskInfo:'任务信息', svEvtNameResource:'资源命名', svEvtTaskCreate:'任务创建',
      svEvtTaskReady:'任务就绪', svEvtTaskBlocked:'任务阻塞', svEvtTaskRun:'任务运行',
      svEvtTaskStop:'任务停止', svEvtTaskTerminate:'任务删除', svEvtStackInfo:'栈信息',
      svEvtIsrEnter:'进入中断', svEvtIsrExit:'退出中断', svEvtIdle:'系统空闲',
      svEvtScheduler:'调度器', svEvtOverflow:'数据溢出',
    },
    en: {
      portConfig:'Port Config', port:'Port', selectPort:'Select Port', refresh:'Refresh',
      baudRate:'Baud Rate', custom:'Custom', dataBits:'Data Bits',
      stopBits:'Stop Bits', parity:'Parity', flowControl:'Flow Ctrl', openPort:'Open Port',
      closePort:'Close Port', connected:'Connected', disconnected:'Disconnected', timedSend:'Timed Send',
      interval:'Interval(ms)', start:'Start', stop:'Stop', presetCmds:'Presets',
      receive:'Receive', protocol:'Protocol', rtt:'RTT', hexDisplay:'HEX Display',
      timestamp:'Timestamp', autoScroll:'Auto Scroll', clear:'Clear', saveData:'Save Data',
      pause:'Pause', channel:'Channel', frameFormat:'Frame Format', customProtocol:'Custom',
      config:'Config', frameHeader:'Frame Header', frameTail:'Frame Tail', lengthPos:'Length Pos',
      lengthBytes:'Length Bytes', crcCheck:'CRC Check', apply:'Apply', hexSend:'HEX Send',
      addNewline:'Add Newline', sendFile:'Send File', send:'Send', sendHistory:'Send History',
      selectHistory:'Select History', noPort:'Please open port first', invalidHex:'Invalid HEX format',
      dataSaved:'Data saved', fileSent:'File sent', fileSendFail:'File send failed',
      sendingFile:'Sending file...', rx:'RX', tx:'TX', data:'Data', length:'Length',
      parsed:'Parsed', slaveAddr:'Slave Addr', funcCode:'Func Code',
      portOpened:'Port opened', portClosed:'Port closed', portError:'Port error',
      displayOptions:'Display Options', encoding:'Encoding', addSerial:'Add Serial', noSerial:'No Serial',
      svEvents:'Events', svEventCount:'Events', svSwitchCount:'Switches', svRunTime:'Runtime',
      svAutoScrollOn:'Auto scroll: On', svAutoScrollOff:'Auto scroll: Off',
      svFollowOn:'Follow: On', svFollowOff:'Follow: Off',
      svTime:'Time', svContext:'Context', svEvent:'Event', svResource:'Resource', svDetail:'Detail',
      svTimeline:'Timeline', svCpuLoad:'CPU Load', svContextPanel:'Context',
      svWaitData:'Waiting for SystemView data...', svWaitSegments:'Waiting for run segments...',
      svTaskCount:'Tasks', svName:'Name', svType:'Type', svCore:'Core', svStack:'Stack Information',
      svStackBase:'Stack Base', svStackTotal:'Stack Total', svStackRemain:'Stack Remain', svStackPeak:'Peak Used',
      svActivations:'Activations', svTotalRun:'Total Run Time', svLastRun:'Last Run Time',
      svMinRun:'Min Run Time', svMaxRun:'Max Run Time',
      svSmartFocus:'Smart focus on recent task', svFollowFrozen:'Follow paused', svNonIdleLoad:'Non-idle load in current window',
      svEvtTraceStart:'Trace Start', svEvtTraceStop:'Trace Stop', svEvtSystemDesc:'System Desc',
      svEvtTaskInfo:'Task Info', svEvtNameResource:'Name Resource', svEvtTaskCreate:'Task Create',
      svEvtTaskReady:'Task Ready', svEvtTaskBlocked:'Task Blocked', svEvtTaskRun:'Task Run',
      svEvtTaskStop:'Task Stop', svEvtTaskTerminate:'Task Terminate', svEvtStackInfo:'Stack Info',
      svEvtIsrEnter:'ISR Enter', svEvtIsrExit:'ISR Exit', svEvtIdle:'System Idle',
      svEvtScheduler:'Scheduler', svEvtOverflow:'Overflow',
    }
  },
  t(key) { return this.translations[this.currentLang][key] || key; },
  toggleLang() { this.setLang(this.currentLang === 'zh' ? 'en' : 'zh'); },
  setLang(lang) {
    this.currentLang = lang;
    this.updateUI();
    if (typeof renderFreertosView === 'function') renderFreertosView();
  },
  updateUI() {
    document.querySelectorAll('[data-i18n]').forEach(el => {
      const key = el.getAttribute('data-i18n');
      const text = this.t(key);
      if (text) el.textContent = text;
    });
  }
};

