#include "serialmanager.h"
#include <QCoreApplication>

#include <QSerialPortInfo>
#include <QVariantMap>
#include <algorithm>
#include <climits>

SerialManager::SerialManager(QObject *parent)
    : QObject(parent)
    , m_settings(QStringLiteral("LBView"), QStringLiteral("LBView"))
{
    loadSettings();
    refreshPorts();
    restoreSessions();
}

int SerialManager::portNumber(const QString &portName)
{
    QString digits;
    for (const QChar &c : portName) {
        if (c.isDigit())
            digits += c;
    }
    bool ok = false;
    const int number = digits.toInt(&ok);
    return ok ? number : INT_MAX;
}

QVariantList SerialManager::sessions() const
{
    QVariantList list;
    list.reserve(m_sessions.size());
    for (SerialSession *session : m_sessions)
        list.append(QVariant::fromValue<QObject *>(session));
    return list;
}

SerialSession *SerialManager::currentSession() const
{
    if (m_currentIndex < 0 || m_currentIndex >= m_sessions.size())
        return nullptr;
    return m_sessions.at(m_currentIndex);
}

void SerialManager::refreshPorts()
{
    QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    std::sort(ports.begin(), ports.end(), [](const QSerialPortInfo &a, const QSerialPortInfo &b) {
        return portNumber(a.portName()) < portNumber(b.portName());
    });

    QVariantList list;
    list.reserve(ports.size());
    for (const QSerialPortInfo &info : ports) {
        const QString desc = info.description().trimmed();
        const QString display = desc.isEmpty()
            ? info.portName()
            : info.portName() + QStringLiteral(" · ") + desc;

        QVariantMap item;
        item.insert(QStringLiteral("name"), info.portName());
        item.insert(QStringLiteral("displayName"), display);
        item.insert(QStringLiteral("description"), desc);
        item.insert(QStringLiteral("manufacturer"), info.manufacturer());
        list.append(item);
    }

    m_ports = list;
    emit portsChanged();

    SerialSession *session = currentSession();
    if (session && session->portName().isEmpty() && !m_ports.isEmpty())
        session->setPortName(m_ports.first().toMap().value(QStringLiteral("name")).toString());
}

void SerialManager::connectSession(SerialSession *session)
{
    connect(session, &SerialSession::textSent, this, &SerialManager::addHistory);
    connect(session, &SerialSession::portNameChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::configChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::hexDisplayChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::showTimestampChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::autoScrollChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::encodingChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::sendOptionsChanged, this, &SerialManager::saveSessions);
    connect(session, &SerialSession::timedIntervalChanged, this, &SerialManager::saveSessions);
    connect(session->protocolParser(), &ProtocolParser::configChanged, this, &SerialManager::saveSessions);
}

void SerialManager::restoreSessions()
{
    m_restoring = true;
    if (m_savedSessions.isEmpty()) {
        m_restoring = false;
        addSession();
        return;
    }

    for (const QVariant &entry : m_savedSessions) {
        const QVariantMap map = entry.toMap();
        auto *session = new SerialSession(QStringLiteral("串口%1").arg(m_nextId++), this);
        connectSession(session);
        session->applyVariantMap(map);

        const QString savedPort = session->portName();
        bool exists = false;
        for (const QVariant &portEntry : m_ports) {
            if (portEntry.toMap().value(QStringLiteral("name")).toString() == savedPort) {
                exists = true;
                break;
            }
        }
        if (!exists && !m_ports.isEmpty())
            session->setPortName(m_ports.first().toMap().value(QStringLiteral("name")).toString());

        m_sessions.append(session);
    }

    m_currentIndex = qBound(0, m_savedIndex, m_sessions.size() - 1);
    m_restoring = false;
    emit sessionsChanged();
    emit currentIndexChanged();
}

void SerialManager::saveSessions()
{
    if (m_restoring)
        return;
    // 演示模式（--demo）不改写用户保存的会话配置
    if (QCoreApplication::arguments().contains(QStringLiteral("--demo")))
        return;

    QVariantList list;
    list.reserve(m_sessions.size());
    for (SerialSession *session : m_sessions)
        list.append(session->toVariantMap());

    m_settings.setValue(QStringLiteral("sessions"), list);
    m_settings.setValue(QStringLiteral("currentSessionIndex"), m_currentIndex);
    m_settings.sync();
}

void SerialManager::addSession()
{
    auto *session = new SerialSession(QStringLiteral("串口%1").arg(m_nextId++), this);
    connectSession(session);

    SerialSession *current = currentSession();
    if (current) {
        QVariantMap cfg = current->toVariantMap();
        cfg.remove(QStringLiteral("portName"));
        session->applyVariantMap(cfg);
    }

    QString portName;
    if (current)
        portName = current->portName();
    bool exists = false;
    for (const QVariant &portEntry : m_ports) {
        if (portEntry.toMap().value(QStringLiteral("name")).toString() == portName) {
            exists = true;
            break;
        }
    }
    if (!exists && !m_ports.isEmpty())
        portName = m_ports.first().toMap().value(QStringLiteral("name")).toString();
    if (!portName.isEmpty())
        session->setPortName(portName);

    m_sessions.append(session);
    m_currentIndex = m_sessions.size() - 1;
    emit sessionsChanged();
    emit currentIndexChanged();
    saveSessions();
}

void SerialManager::removeSession(int index)
{
    if (m_sessions.size() <= 1 || index < 0 || index >= m_sessions.size())
        return;

    SerialSession *session = m_sessions.takeAt(index);
    session->closePort();
    session->deleteLater();

    if (m_currentIndex >= m_sessions.size())
        m_currentIndex = m_sessions.size() - 1;
    else if (index < m_currentIndex)
        --m_currentIndex;

    emit sessionsChanged();
    emit currentIndexChanged();
    saveSessions();
}

void SerialManager::selectSession(int index)
{
    if (index < 0 || index >= m_sessions.size() || index == m_currentIndex)
        return;
    m_currentIndex = index;
    emit currentIndexChanged();
    saveSessions();
}

void SerialManager::loadSettings()
{
    m_presets = m_settings.value(QStringLiteral("presets")).toList();
    if (m_presets.isEmpty()) {
        auto makePreset = [](const QString &name, const QString &value) {
            QVariantMap map;
            map.insert(QStringLiteral("name"), name);
            map.insert(QStringLiteral("value"), value);
            return map;
        };
        m_presets.append(makePreset(QStringLiteral("AT"), QStringLiteral("AT")));
        m_presets.append(makePreset(QStringLiteral("查询版本"), QStringLiteral("AT+GMR")));
        m_presets.append(makePreset(QStringLiteral("软复位"), QStringLiteral("AT+RST")));
    }
    m_history = m_settings.value(QStringLiteral("history")).toStringList();
    m_savedSessions = m_settings.value(QStringLiteral("sessions")).toList();
    m_savedIndex = m_settings.value(QStringLiteral("currentSessionIndex"), 0).toInt();
}

void SerialManager::savePresets()
{
    m_settings.setValue(QStringLiteral("presets"), m_presets);
    m_settings.sync();
}

void SerialManager::saveHistory()
{
    m_settings.setValue(QStringLiteral("history"), m_history);
    m_settings.sync();
}

void SerialManager::addPreset(const QString &name, const QString &value)
{
    const QString n = name.trimmed();
    const QString v = value.trimmed();
    if (n.isEmpty() || v.isEmpty())
        return;

    QVariantMap map;
    map.insert(QStringLiteral("name"), n);
    map.insert(QStringLiteral("value"), v);
    m_presets.append(map);
    savePresets();
    emit presetsChanged();
}

void SerialManager::removePreset(int index)
{
    if (index < 0 || index >= m_presets.size())
        return;
    m_presets.removeAt(index);
    savePresets();
    emit presetsChanged();
}

void SerialManager::sendPreset(int index)
{
    if (index < 0 || index >= m_presets.size())
        return;
    SerialSession *session = currentSession();
    if (!session)
        return;
    session->sendText(m_presets.at(index).toMap().value(QStringLiteral("value")).toString());
}

void SerialManager::addHistory(const QString &text)
{
    if (text.isEmpty())
        return;
    m_history.removeAll(text);
    m_history.prepend(text);
    while (m_history.size() > 50)
        m_history.removeLast();
    saveHistory();
    emit historyChanged();
}

QVariantMap SerialManager::windowState() const
{
    QVariantMap map;
    map.insert(QStringLiteral("x"), m_settings.value(QStringLiteral("window/x"), -1).toInt());
    map.insert(QStringLiteral("y"), m_settings.value(QStringLiteral("window/y"), -1).toInt());
    map.insert(QStringLiteral("width"), m_settings.value(QStringLiteral("window/width"), 1440).toInt());
    map.insert(QStringLiteral("height"), m_settings.value(QStringLiteral("window/height"), 900).toInt());
    map.insert(QStringLiteral("maximized"), m_settings.value(QStringLiteral("window/maximized"), false).toBool());
    return map;
}

void SerialManager::saveWindowState(int x, int y, int width, int height, bool maximized)
{
    m_settings.setValue(QStringLiteral("window/x"), x);
    m_settings.setValue(QStringLiteral("window/y"), y);
    m_settings.setValue(QStringLiteral("window/width"), width);
    m_settings.setValue(QStringLiteral("window/height"), height);
    m_settings.setValue(QStringLiteral("window/maximized"), maximized);
    m_settings.sync();
}

int SerialManager::sidebarWidth() const
{
    return qBound(220, m_settings.value(QStringLiteral("ui/sidebarWidth"), 296).toInt(), 520);
}

int SerialManager::sendAreaHeight() const
{
    return qBound(130, m_settings.value(QStringLiteral("ui/sendAreaHeight"), 150).toInt(), 400);
}

int SerialManager::plotAreaHeight() const
{
    return qBound(150, m_settings.value(QStringLiteral("ui/plotAreaHeight"), 230).toInt(), 640);
}

void SerialManager::savePlotHeight(int height)
{
    m_settings.setValue(QStringLiteral("ui/plotAreaHeight"), qBound(150, height, 640));
    m_settings.sync();
}

int SerialManager::freertosTimelineHeight() const
{
    return qBound(120, m_settings.value(QStringLiteral("ui/freertosTimelineHeight"), 200).toInt(), 420);
}

int SerialManager::freertosTasksHeight() const
{
    return qBound(140, m_settings.value(QStringLiteral("ui/freertosTasksHeight"), 240).toInt(), 480);
}

int SerialManager::freertosEventsHeight() const
{
    return qBound(180, m_settings.value(QStringLiteral("ui/freertosEventsHeight"), 280).toInt(), 700);
}

void SerialManager::saveUiSizes(int sidebarWidth, int sendAreaHeight, int timelineHeight, int tasksHeight, int eventsHeight)
{
    m_settings.setValue(QStringLiteral("ui/sidebarWidth"), qBound(220, sidebarWidth, 520));
    m_settings.setValue(QStringLiteral("ui/sendAreaHeight"), qBound(130, sendAreaHeight, 400));
    m_settings.setValue(QStringLiteral("ui/freertosTimelineHeight"), qBound(120, timelineHeight, 420));
    m_settings.setValue(QStringLiteral("ui/freertosTasksHeight"), qBound(140, tasksHeight, 480));
    m_settings.setValue(QStringLiteral("ui/freertosEventsHeight"), qBound(180, eventsHeight, 700));
    m_settings.sync();
}

void SerialManager::loadDemoData()
{
    SerialSession *session = currentSession();
    if (!session)
        return;

    m_restoring = true;
    session->loadDemoData();

    bool found = false;
    for (const QVariant &entry : m_ports) {
        if (entry.toMap().value(QStringLiteral("name")).toString() == QStringLiteral("COM3")) {
            found = true;
            break;
        }
    }
    if (!found) {
        QVariantMap item;
        item.insert(QStringLiteral("name"), QStringLiteral("COM3"));
        item.insert(QStringLiteral("displayName"), QStringLiteral("COM3 · CH340 USB-SERIAL"));
        item.insert(QStringLiteral("description"), QStringLiteral("CH340 USB-SERIAL"));
        item.insert(QStringLiteral("manufacturer"), QStringLiteral("wch.cn"));
        m_ports.prepend(item);
        emit portsChanged();
    }
    m_restoring = false;
}
