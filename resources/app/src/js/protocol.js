// ====== 协议解析 ======
function applyProtocolConfig() {
  const headerHex = $('frameHeader').value.replace(/[^0-9a-fA-F]/g, '');
  const tailHex = $('frameTail').value.replace(/[^0-9a-fA-F]/g, '');
  state.protocolConfig = {
    format: $('protocolFormat').value,
    frameHeader: headerHex ? hexToBytes(headerHex) : [],
    frameTail: tailHex ? hexToBytes(tailHex) : [],
    lengthPos: parseInt($('lengthPos').value) || 0,
    lengthBytes: parseInt($('lengthBytes').value) || 1,
    crcCheck: $('crcCheck').value
  };
  $('protocolConfigPanel').style.display = 'none';
}

function applyModbusConfig(format) {
  if (format === 'modbus-rtu') {
    state.protocolConfig = { format: 'modbus-rtu', frameHeader: [], frameTail: [], lengthPos: 2, lengthBytes: 1, crcCheck: 'crc16' };
  } else if (format === 'modbus-ascii') {
    state.protocolConfig = { format: 'modbus-ascii', frameHeader: [0x3A], frameTail: [0x0D, 0x0A], lengthPos: -1, lengthBytes: 0, crcCheck: 'lrc' };
  }
}

function parseProtocol(data) {
  const prev = state.protocolBuffer;
  const combined = new Uint8Array(prev.length + data.length);
  combined.set(prev); combined.set(data, prev.length);
  state.protocolBuffer = combined;
  if (state.protocolBuffer.length > 4096) state.protocolBuffer = state.protocolBuffer.slice(-2048);
  const config = state.protocolConfig;
  if (config.format === 'modbus-rtu') parseModbusRTU();
  else if (config.format === 'modbus-ascii') parseModbusASCII();
  else parseCustomProtocol();
}

function parseCustomProtocol() {
  const config = state.protocolConfig;
  const buf = state.protocolBuffer;
  while (buf.length > 0) {
    let headerPos = findBytes(buf, config.frameHeader);
    if (headerPos === -1) { state.protocolBuffer = new Uint8Array(0); return; }
    if (headerPos > 0) state.protocolBuffer = buf.slice(headerPos);
    const frameStart = config.frameHeader.length;
    if (state.protocolBuffer.length < frameStart + config.lengthPos + config.lengthBytes) return;
    let frameLength = 0;
    for (let i = 0; i < config.lengthBytes; i++) frameLength = (frameLength << 8) | state.protocolBuffer[frameStart + config.lengthPos + i];
    const totalLength = frameStart + config.lengthPos + config.lengthBytes + frameLength + config.frameTail.length;
    if (state.protocolBuffer.length < totalLength) return;
    const frameData = state.protocolBuffer.slice(0, totalLength);
    if (config.frameTail.length > 0) {
      const tailStart = totalLength - config.frameTail.length;
      const tailMatch = config.frameTail.every((byte, i) => frameData[tailStart + i] === byte);
      if (!tailMatch) { state.protocolBuffer = state.protocolBuffer.slice(1); continue; }
    }
    let crcValid = true;
    if (config.crcCheck !== 'none') {
      const crcLen = config.crcCheck === 'crc32' ? 4 : config.crcCheck === 'crc16' ? 2 : 1;
      const dataForCrc = frameData.slice(0, totalLength - config.frameTail.length - crcLen);
      const crcInFrame = frameData.slice(totalLength - config.frameTail.length - crcLen, totalLength - config.frameTail.length);
      const calculatedCrc = calculateCRC(dataForCrc, config.crcCheck);
      crcValid = calculatedCrc.length === crcInFrame.length && calculatedCrc.every((b, i) => b === crcInFrame[i]);
    }
    displayProtocolFrame(frameData, config, crcValid);
    state.protocolBuffer = state.protocolBuffer.slice(totalLength);
  }
}

function parseModbusRTU() {
  const buf = state.protocolBuffer;
  while (buf.length >= 4) {
    const funcCode = buf[1];
    let frameLength;
    if ([0x01, 0x02, 0x03, 0x04].includes(funcCode)) {
      if (buf.length < 3) return;
      frameLength = 3 + buf[2] + 2;
    } else if ([0x05, 0x06, 0x0F, 0x10].includes(funcCode)) {
      frameLength = 8;
    } else { frameLength = 8; }
    if (buf.length < frameLength) return;
    const frameData = buf.slice(0, frameLength);
    const dataForCrc = frameData.slice(0, -2);
    const crcInFrame = frameData.slice(-2);
    const calculatedCrc = calculateCRC(dataForCrc, 'crc16');
    const crcValid = calculatedCrc.length === 2 && calculatedCrc[0] === crcInFrame[0] && calculatedCrc[1] === crcInFrame[1];
    displayModbusFrame(frameData, 'RTU', crcValid);
    state.protocolBuffer = buf.slice(frameLength);
  }
}

function parseModbusASCII() {
  const buf = state.protocolBuffer;
  const startIdx = buf.indexOf(0x3A);
  if (startIdx === -1) { state.protocolBuffer = new Uint8Array(0); return; }
  if (startIdx > 0) state.protocolBuffer = buf.slice(startIdx);
  const endIdx = state.protocolBuffer.indexOf(0x0D);
  if (endIdx === -1) return;
  const frameData = state.protocolBuffer.slice(0, endIdx + 2);
  displayModbusFrame(frameData, 'ASCII', true);
  state.protocolBuffer = state.protocolBuffer.slice(endIdx + 2);
}

function displayProtocolFrame(frameData, config, crcValid) {
  const container = $('protocolDisplay');
  const frame = document.createElement('div');
  frame.className = 'protocol-frame';
  const headerLen = config.frameHeader.length;
  const tailLen = config.frameTail.length;
  const crcLen = config.crcCheck === 'crc32' ? 4 : config.crcCheck === 'crc16' ? 2 : config.crcCheck === 'crc8' ? 1 : 0;
  let html = `<div class="frame-header">${i18n.t('parsed')} ${crcValid ? '✓' : '✗ CRC'} [${formatTimestamp()}]</div><div class="frame-data">`;
  if (headerLen > 0) html += formatFrameField(frameData.slice(0, headerLen), 'field-header', i18n.t('frameHeader'));
  const lenStart = headerLen;
  const lenEnd = lenStart + config.lengthPos + config.lengthBytes;
  if (config.lengthPos > 0) html += formatFrameField(frameData.slice(lenStart, headerLen + config.lengthPos), 'field-data', '');
  if (config.lengthBytes > 0) html += formatFrameField(frameData.slice(headerLen + config.lengthPos, lenEnd), 'field-length', i18n.t('length'));
  const dataEnd = frameData.length - tailLen - crcLen;
  if (dataEnd > lenEnd) html += formatFrameField(frameData.slice(lenEnd, dataEnd), 'field-data', i18n.t('data'));
  if (crcLen > 0) html += formatFrameField(frameData.slice(dataEnd, dataEnd + crcLen), 'field-crc', i18n.t('crcCheck'));
  if (tailLen > 0) html += formatFrameField(frameData.slice(frameData.length - tailLen), 'field-tail', i18n.t('frameTail'));
  html += '</div>';
  frame.innerHTML = html;
  container.appendChild(frame);
  container.scrollTop = container.scrollHeight;
}

function displayModbusFrame(frameData, mode, crcValid) {
  const container = $('protocolDisplay');
  const frame = document.createElement('div');
  frame.className = 'protocol-frame';
  let html = `<div class="frame-header">Modbus ${mode} ${crcValid ? '✓' : '✗ CRC'} [${formatTimestamp()}]</div><div class="frame-data">`;
  if (mode === 'RTU') {
    html += formatFrameField(frameData.slice(0, 1), 'field-header', i18n.t('slaveAddr'));
    html += formatFrameField(frameData.slice(1, 2), 'field-length', i18n.t('funcCode'));
    if (frameData.length > 4) html += formatFrameField(frameData.slice(2, -2), 'field-data', i18n.t('data'));
    html += formatFrameField(frameData.slice(-2), 'field-crc', 'CRC');
  } else {
    html += `<span class="frame-field field-header">${uint8ToHex(frameData)}</span>`;
  }
  html += '</div>';
  frame.innerHTML = html;
  container.appendChild(frame);
  container.scrollTop = container.scrollHeight;
}

function formatFrameField(buffer, className, label) {
  const hex = uint8ToHex(buffer);
  return `<span class="frame-field ${className}" title="${label}: ${hex}">${hex}</span>`;
}

// ====== CRC 计算 ======
function calculateCRC(buffer, type) {
  if (type === 'crc16') {
    let crc = 0xFFFF;
    for (let i = 0; i < buffer.length; i++) {
      crc ^= buffer[i];
      for (let j = 0; j < 8; j++) { if (crc & 0x0001) crc = (crc >> 1) ^ 0xA001; else crc >>= 1; }
    }
    return new Uint8Array([crc & 0xFF, (crc >> 8) & 0xFF]);
  } else if (type === 'crc8') {
    let crc = 0x00;
    for (let i = 0; i < buffer.length; i++) {
      crc ^= buffer[i];
      for (let j = 0; j < 8; j++) { if (crc & 0x80) crc = (crc << 1) ^ 0x07; else crc <<= 1; crc &= 0xFF; }
    }
    return new Uint8Array([crc]);
  } else if (type === 'crc32') {
    let crc = 0xFFFFFFFF;
    for (let i = 0; i < buffer.length; i++) {
      crc ^= buffer[i];
      for (let j = 0; j < 8; j++) { if (crc & 1) crc = (crc >>> 1) ^ 0xEDB88320; else crc >>>= 1; }
    }
    crc = (crc ^ 0xFFFFFFFF) >>> 0;
    return new Uint8Array([(crc >> 24) & 0xFF, (crc >> 16) & 0xFF, (crc >> 8) & 0xFF, crc & 0xFF]);
  } else if (type === 'lrc') {
    let lrc = 0;
    for (let i = 0; i < buffer.length; i++) lrc = (lrc + buffer[i]) & 0xFF;
    lrc = ((~lrc) + 1) & 0xFF;
    return new Uint8Array([lrc]);
  }
  return new Uint8Array(0);
}

function findBytes(buffer, bytes) {
  if (bytes.length === 0) return 0;
  for (let i = 0; i <= buffer.length - bytes.length; i++) {
    let found = true;
    for (let j = 0; j < bytes.length; j++) { if (buffer[i + j] !== bytes[j]) { found = false; break; } }
    if (found) return i;
  }
  return -1;
}

function hexToBytes(hex) {
  const bytes = [];
  for (let i = 0; i < hex.length; i += 2) bytes.push(parseInt(hex.substr(i, 2), 16));
  return bytes;
}

