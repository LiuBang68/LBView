// ====== 速率统计 ======
function startRateCounter() {
  setInterval(() => {
    const inst = getCurrentSerial();
    if (inst) {
      inst.rxRate = inst.rxBytes - inst.rxRatePrev;
      inst.txRate = inst.txBytes - inst.txRatePrev;
      inst.rxRatePrev = inst.rxBytes;
      inst.txRatePrev = inst.txBytes;
      $('dataRate').textContent = `RX: ${formatRate(inst.rxRate)} | TX: ${formatRate(inst.txRate)}`;
    } else {
      $('dataRate').textContent = `RX: 0 B/s | TX: 0 B/s`;
    }
  }, 1000);
}

function formatRate(bps) {
  if (bps < 1024) return bps + ' B/s';
  if (bps < 1024 * 1024) return (bps / 1024).toFixed(1) + ' KB/s';
  return (bps / (1024 * 1024)).toFixed(1) + ' MB/s';
}
