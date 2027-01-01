// LBView 自定义解码脚本示例：按行解析 key=value 文本帧，例如：
//   T=25.3,H=52.1,V=3.31\n
// 用法：协议页「帧格式」选「自定义脚本」，再选择本文件。
// 脚本约定：
//   function decode(bytes)  bytes 为本次收到的字节数组（0-255）
//   返回帧对象或帧对象数组：
//     { summary: "摘要", rawHex: "原始 HEX（可选）", ok: true,
//       fields: [ { label: "名称", value: "值", tone: "data" } ] }
//   tone 可选：header / addr / length / func / data / crc / tail / error
//   可选函数：init() 加载后调用；flush() 空闲时调用（返回同上）
//   助手对象 lb：hex(bytes)、bytes(str)、crc8/crc16/crc32/lrc(bytes)、
//   u16be/u16le/u32be/u32le(bytes, offset)
var buf = "";

function init() {
    buf = "";
}

function toBytes(s) {
    var out = [];
    for (var i = 0; i < s.length; i++)
        out.push(s.charCodeAt(i) & 0xFF);
    return out;
}

function decode(bytes) {
    for (var i = 0; i < bytes.length; i++)
        buf += String.fromCharCode(bytes[i] & 0xFF);
    var frames = [];
    var pos;
    while ((pos = buf.indexOf("\n")) >= 0) {
        var line = buf.slice(0, pos).replace(/\r$/, "").trim();
        buf = buf.slice(pos + 1);
        if (!line)
            continue;
        var fields = [];
        var parts = line.split(",");
        var ok = true;
        for (var k = 0; k < parts.length; k++) {
            var kv = parts[k].split("=");
            if (kv.length !== 2) {
                ok = false;
                break;
            }
            fields.push({ label: kv[0].trim(), value: kv[1].trim(), tone: "data" });
        }
        frames.push({
            summary: ok ? ("传感器帧 · " + line) : ("无法解析：" + line),
            rawHex: lb.hex(toBytes(line)),
            ok: ok,
            fields: fields
        });
    }
    return frames;
}

function flush() {
    return [];
}
