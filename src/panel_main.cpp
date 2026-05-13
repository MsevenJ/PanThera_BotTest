#include <QApplication>
#include <QCheckBox>
#include <QDateTime>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkProxy>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStringConverter>
#include <QSpinBox>
#include <QStringList>
#include <QTextStream>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#include <functional>
#include <memory>

#include "adapters/dobot/dobot_tcp_client.h"

using panthera::adapters::dobot::DobotCommandResult;
using panthera::adapters::dobot::DobotConnectionSettings;
using panthera::adapters::dobot::DobotControllerClient;
using panthera::adapters::dobot::DobotMotionOptions;
using panthera::adapters::dobot::DobotPose;

namespace {

QString robotModeText(int mode)
{
    switch (mode) {
    case 1:
        return QStringLiteral("INIT 初始化");
    case 2:
        return QStringLiteral("BRAKE_OPEN 抱闸松开");
    case 3:
        return QStringLiteral("POWEROFF 下电");
    case 4:
        return QStringLiteral("DISABLED 未使能");
    case 5:
        return QStringLiteral("ENABLE_IDLE 已使能空闲");
    case 6:
        return QStringLiteral("BACKDRIVE 拖拽");
    case 7:
        return QStringLiteral("RUNNING 运行中");
    case 8:
        return QStringLiteral("SINGLE_MOVE 单次运动");
    case 9:
        return QStringLiteral("ERROR 报警");
    case 10:
        return QStringLiteral("PAUSE 暂停");
    case 11:
        return QStringLiteral("COLLISION 碰撞");
    default:
        return QStringLiteral("UNKNOWN 未知");
    }
}

QString poseText(const DobotPose& pose)
{
    return QStringLiteral("X=%1  Y=%2  Z=%3  Rx=%4  Ry=%5  Rz=%6")
        .arg(pose.x, 0, 'f', 3)
        .arg(pose.y, 0, 'f', 3)
        .arg(pose.z, 0, 'f', 3)
        .arg(pose.rx, 0, 'f', 3)
        .arg(pose.ry, 0, 'f', 3)
        .arg(pose.rz, 0, 'f', 3);
}

QString resultLine(const QString& name, const DobotCommandResult& result, const QString& errorMessage = {})
{
    QString status;
    if (result.ok()) {
        status = QStringLiteral("通过");
    } else if (!result.protocolValid()) {
        status = QStringLiteral("协议失败");
    } else {
        status = QStringLiteral("ErrorID=%1").arg(result.errorId);
    }

    QString line = QStringLiteral("%1：%2").arg(name, status);
    if (!result.payload.isEmpty()) {
        line += QStringLiteral("，返回值=%1").arg(result.payload);
    }
    if (!errorMessage.isEmpty()) {
        line += QStringLiteral("，原因=%1").arg(errorMessage);
    } else if (!result.protocolError.isEmpty()) {
        line += QStringLiteral("，原因=%1").arg(result.protocolError);
    }
    return line;
}

bool parsePoseText(const QString& text, DobotPose* pose, QString* errorMessage)
{
    const QStringList parts = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.size() != 6) {
        *errorMessage = QStringLiteral("目标点必须是 6 个逗号分隔数字：x,y,z,rx,ry,rz");
        return false;
    }

    QVector<double> values;
    values.reserve(6);
    for (const QString& part : parts) {
        bool ok = false;
        const double value = part.trimmed().toDouble(&ok);
        if (!ok) {
            *errorMessage = QStringLiteral("目标点里有无法识别的数字：%1").arg(part);
            return false;
        }
        values.push_back(value);
    }

    *pose = DobotPose {values[0], values[1], values[2], values[3], values[4], values[5]};
    return true;
}

class BusyCursor final {
public:
    BusyCursor()
    {
        QApplication::setOverrideCursor(Qt::WaitCursor);
    }

    ~BusyCursor()
    {
        QApplication::restoreOverrideCursor();
    }
};

class TestPanel final : public QWidget {
public:
    explicit TestPanel(QWidget* parent = nullptr)
        : QWidget(parent)
    {
        setWindowTitle(QStringLiteral("DOBOT 接口测试面板"));
        resize(980, 720);
        buildUi();
        setAllStatusUntested();
        appendLog(QStringLiteral("面板已启动。建议顺序：连接检查 -> 只读体检 -> 低速准备 -> 上电使能 -> 小幅运动。"));
    }

private:
    void buildUi()
    {
        auto* root = new QVBoxLayout(this);

        auto* connectionBox = new QGroupBox(QStringLiteral("连接设置"), this);
        auto* connectionLayout = new QGridLayout(connectionBox);
        m_hostEdit = new QLineEdit(QStringLiteral("192.168.5.1"), connectionBox);
        m_portSpin = new QSpinBox(connectionBox);
        m_portSpin->setRange(1, 65535);
        m_portSpin->setValue(29999);
        m_timeoutSpin = new QSpinBox(connectionBox);
        m_timeoutSpin->setRange(500, 30000);
        m_timeoutSpin->setValue(3000);
        m_timeoutSpin->setSuffix(QStringLiteral(" ms"));

        connectionLayout->addWidget(new QLabel(QStringLiteral("控制器 IP"), connectionBox), 0, 0);
        connectionLayout->addWidget(m_hostEdit, 0, 1);
        connectionLayout->addWidget(new QLabel(QStringLiteral("Dashboard 端口"), connectionBox), 0, 2);
        connectionLayout->addWidget(m_portSpin, 0, 3);
        connectionLayout->addWidget(new QLabel(QStringLiteral("超时"), connectionBox), 0, 4);
        connectionLayout->addWidget(m_timeoutSpin, 0, 5);
        root->addWidget(connectionBox);

        auto* statusBox = new QGroupBox(QStringLiteral("测试状态"), this);
        auto* statusLayout = new QGridLayout(statusBox);
        addStatusRow(statusLayout, 0, QStringLiteral("网络连接"), m_connectionStatus);
        addStatusRow(statusLayout, 1, QStringLiteral("只读体检"), m_probeStatus);
        addStatusRow(statusLayout, 2, QStringLiteral("低速准备"), m_prepareStatus);
        addStatusRow(statusLayout, 3, QStringLiteral("上电使能"), m_enableStatus);
        addStatusRow(statusLayout, 4, QStringLiteral("IO 读取"), m_ioStatus);
        addStatusRow(statusLayout, 5, QStringLiteral("运动测试"), m_motionStatus);

        m_modeLabel = new QLabel(QStringLiteral("-"), statusBox);
        m_poseLabel = new QLabel(QStringLiteral("-"), statusBox);
        m_jointLabel = new QLabel(QStringLiteral("-"), statusBox);
        statusLayout->addWidget(new QLabel(QStringLiteral("RobotMode"), statusBox), 0, 2);
        statusLayout->addWidget(m_modeLabel, 0, 3);
        statusLayout->addWidget(new QLabel(QStringLiteral("当前位置"), statusBox), 1, 2);
        statusLayout->addWidget(m_poseLabel, 1, 3);
        statusLayout->addWidget(new QLabel(QStringLiteral("关节角"), statusBox), 2, 2);
        statusLayout->addWidget(m_jointLabel, 2, 3);
        statusLayout->setColumnStretch(3, 1);
        root->addWidget(statusBox);

        auto* buttonRow = new QHBoxLayout();
        auto* connectButton = new QPushButton(QStringLiteral("1. 连接检查"), this);
        auto* probeButton = new QPushButton(QStringLiteral("2. 只读体检"), this);
        auto* prepareButton = new QPushButton(QStringLiteral("3. 低速准备"), this);
        auto* ioButton = new QPushButton(QStringLiteral("IO 读取"), this);
        auto* reportButton = new QPushButton(QStringLiteral("保存报告"), this);
        buttonRow->addWidget(connectButton);
        buttonRow->addWidget(probeButton);
        buttonRow->addWidget(prepareButton);
        buttonRow->addWidget(ioButton);
        buttonRow->addStretch();
        buttonRow->addWidget(reportButton);
        root->addLayout(buttonRow);

        auto* safetyBox = new QGroupBox(QStringLiteral("需要现场确认的操作"), this);
        auto* safetyLayout = new QGridLayout(safetyBox);
        m_confirmPower = new QCheckBox(QStringLiteral("现场已确认安全，允许上电并使能"), safetyBox);
        m_confirmMotion = new QCheckBox(QStringLiteral("现场已确认安全，允许机械臂小幅运动"), safetyBox);
        auto* enableButton = new QPushButton(QStringLiteral("4. 上电使能"), safetyBox);
        auto* fillTargetButton = new QPushButton(QStringLiteral("用当前位置 + Z 5mm 填入目标"), safetyBox);
        auto* moveButton = new QPushButton(QStringLiteral("5. 小幅运动测试"), safetyBox);
        m_targetPoseEdit = new QLineEdit(safetyBox);
        m_targetPoseEdit->setPlaceholderText(QStringLiteral("x,y,z,rx,ry,rz"));
        m_speedFactorSpin = new QSpinBox(safetyBox);
        m_speedFactorSpin->setRange(1, 100);
        m_speedFactorSpin->setValue(20);
        m_accelSpin = new QSpinBox(safetyBox);
        m_accelSpin->setRange(1, 100);
        m_accelSpin->setValue(10);
        m_velocitySpin = new QSpinBox(safetyBox);
        m_velocitySpin->setRange(1, 100);
        m_velocitySpin->setValue(10);
        m_userSpin = new QSpinBox(safetyBox);
        m_userSpin->setRange(0, 50);
        m_toolSpin = new QSpinBox(safetyBox);
        m_toolSpin->setRange(0, 50);
        m_zOffsetSpin = new QDoubleSpinBox(safetyBox);
        m_zOffsetSpin->setRange(-50.0, 50.0);
        m_zOffsetSpin->setValue(5.0);
        m_zOffsetSpin->setDecimals(1);
        m_zOffsetSpin->setSuffix(QStringLiteral(" mm"));

        safetyLayout->addWidget(new QLabel(QStringLiteral("全局速度"), safetyBox), 0, 0);
        safetyLayout->addWidget(m_speedFactorSpin, 0, 1);
        safetyLayout->addWidget(new QLabel(QStringLiteral("加速度"), safetyBox), 0, 2);
        safetyLayout->addWidget(m_accelSpin, 0, 3);
        safetyLayout->addWidget(new QLabel(QStringLiteral("运动速度"), safetyBox), 0, 4);
        safetyLayout->addWidget(m_velocitySpin, 0, 5);
        safetyLayout->addWidget(new QLabel(QStringLiteral("User"), safetyBox), 1, 0);
        safetyLayout->addWidget(m_userSpin, 1, 1);
        safetyLayout->addWidget(new QLabel(QStringLiteral("Tool"), safetyBox), 1, 2);
        safetyLayout->addWidget(m_toolSpin, 1, 3);
        safetyLayout->addWidget(new QLabel(QStringLiteral("Z 偏移"), safetyBox), 1, 4);
        safetyLayout->addWidget(m_zOffsetSpin, 1, 5);
        safetyLayout->addWidget(m_confirmPower, 2, 0, 1, 3);
        safetyLayout->addWidget(enableButton, 2, 3);
        safetyLayout->addWidget(m_confirmMotion, 3, 0, 1, 3);
        safetyLayout->addWidget(fillTargetButton, 3, 3);
        safetyLayout->addWidget(moveButton, 3, 4);
        safetyLayout->addWidget(m_targetPoseEdit, 4, 0, 1, 6);
        root->addWidget(safetyBox);

        m_log = new QPlainTextEdit(this);
        m_log->setReadOnly(true);
        root->addWidget(m_log, 1);

        connect(connectButton, &QPushButton::clicked, this, [this] { runConnectionCheck(); });
        connect(probeButton, &QPushButton::clicked, this, [this] { runProbe(); });
        connect(prepareButton, &QPushButton::clicked, this, [this] { runPrepare(false); });
        connect(enableButton, &QPushButton::clicked, this, [this] { runEnable(); });
        connect(ioButton, &QPushButton::clicked, this, [this] { runIoRead(); });
        connect(fillTargetButton, &QPushButton::clicked, this, [this] { fillSmallMoveTarget(); });
        connect(moveButton, &QPushButton::clicked, this, [this] { runMotion(); });
        connect(reportButton, &QPushButton::clicked, this, [this] { saveReport(); });
    }

    void addStatusRow(QGridLayout* layout, int row, const QString& title, QLabel*& label)
    {
        layout->addWidget(new QLabel(title, this), row, 0);
        label = new QLabel(this);
        label->setMinimumWidth(120);
        label->setAlignment(Qt::AlignCenter);
        layout->addWidget(label, row, 1);
    }

    void setAllStatusUntested()
    {
        setStatus(m_connectionStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
        setStatus(m_probeStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
        setStatus(m_prepareStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
        setStatus(m_enableStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
        setStatus(m_ioStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
        setStatus(m_motionStatus, QStringLiteral("未测试"), QStringLiteral("#6b7280"));
    }

    void setPass(QLabel* label)
    {
        setStatus(label, QStringLiteral("通过"), QStringLiteral("#15803d"));
    }

    void setFail(QLabel* label)
    {
        setStatus(label, QStringLiteral("失败"), QStringLiteral("#b91c1c"));
    }

    void setRunning(QLabel* label)
    {
        setStatus(label, QStringLiteral("测试中"), QStringLiteral("#0369a1"));
    }

    void setStatus(QLabel* label, const QString& text, const QString& color)
    {
        label->setText(text);
        label->setStyleSheet(QStringLiteral(
                                 "QLabel { color: white; background: %1; border-radius: 4px; padding: 5px 10px; }")
                                 .arg(color));
        qApp->processEvents();
    }

    void appendLog(const QString& text)
    {
        m_log->appendPlainText(QStringLiteral("[%1] %2").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), text));
    }

    DobotConnectionSettings settings() const
    {
        DobotConnectionSettings value;
        value.host = m_hostEdit->text().trimmed();
        value.commandPort = static_cast<quint16>(m_portSpin->value());
        value.timeoutMs = m_timeoutSpin->value();
        return value;
    }

    std::unique_ptr<DobotControllerClient> connectedClient(QLabel* statusLabel)
    {
        auto client = std::make_unique<DobotControllerClient>(settings());
        QString errorMessage;
        if (!client->connectToController(&errorMessage)) {
            appendLog(QStringLiteral("连接失败：%1").arg(errorMessage));
            setFail(statusLabel);
            return {};
        }
        appendLog(QStringLiteral("连接成功：%1:%2").arg(settings().host).arg(settings().commandPort));
        setPass(m_connectionStatus);
        return client;
    }

    bool runCommand(
        DobotControllerClient&,
        const QString& name,
        const std::function<DobotCommandResult(QString*)>& command)
    {
        QString errorMessage;
        const DobotCommandResult result = command(&errorMessage);
        appendLog(resultLine(name, result, errorMessage));
        return result.ok();
    }

    void runConnectionCheck()
    {
        BusyCursor cursor;
        setRunning(m_connectionStatus);
        auto client = connectedClient(m_connectionStatus);
        if (client != nullptr) {
            client->disconnectFromController();
        }
    }

    bool runProbeWithClient(DobotControllerClient& client)
    {
        bool ok = true;

        int mode = 0;
        ok = runCommand(client, QStringLiteral("RobotMode"), [&](QString* error) {
                 return client.robotMode(&mode, error);
             })
            && ok;
        m_modeLabel->setText(mode > 0 ? QStringLiteral("%1 (%2)").arg(mode).arg(robotModeText(mode)) : QStringLiteral("-"));

        DobotPose pose;
        ok = runCommand(client, QStringLiteral("GetPose"), [&](QString* error) {
                 return client.getPose(&pose, error);
             })
            && ok;
        if (ok) {
            m_lastPose = pose;
            m_hasLastPose = true;
            m_poseLabel->setText(poseText(pose));
        }

        panthera::adapters::dobot::DobotJointAngles joints;
        ok = runCommand(client, QStringLiteral("GetAngle"), [&](QString* error) {
                 return client.getAngle(&joints, error);
             })
            && ok;
        m_jointLabel->setText(QStringLiteral("J1=%1  J2=%2  J3=%3  J4=%4  J5=%5  J6=%6")
                                  .arg(joints.j1, 0, 'f', 3)
                                  .arg(joints.j2, 0, 'f', 3)
                                  .arg(joints.j3, 0, 'f', 3)
                                  .arg(joints.j4, 0, 'f', 3)
                                  .arg(joints.j5, 0, 'f', 3)
                                  .arg(joints.j6, 0, 'f', 3));

        qint64 commandId = 0;
        ok = runCommand(client, QStringLiteral("GetCurrentCommandID"), [&](QString* error) {
                 return client.getCurrentCommandId(&commandId, error);
             })
            && ok;
        appendLog(QStringLiteral("当前队列 ID：%1").arg(commandId));
        return ok;
    }

    void runProbe()
    {
        BusyCursor cursor;
        setRunning(m_probeStatus);
        auto client = connectedClient(m_probeStatus);
        if (client == nullptr) {
            setFail(m_probeStatus);
            return;
        }

        const bool ok = runProbeWithClient(*client);
        setStatusByBool(m_probeStatus, ok);
        client->disconnectFromController();
    }

    bool runPrepareWithClient(DobotControllerClient& client)
    {
        bool ok = true;
        ok = runCommand(client, QStringLiteral("RequestControl"), [&](QString* error) {
                 return client.requestControl(error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("ClearError"), [&](QString* error) {
                 return client.clearError(error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("SpeedFactor"), [&](QString* error) {
                 return client.speedFactor(m_speedFactorSpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("User"), [&](QString* error) {
                 return client.user(m_userSpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("Tool"), [&](QString* error) {
                 return client.tool(m_toolSpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("AccJ"), [&](QString* error) {
                 return client.accJ(m_accelSpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("AccL"), [&](QString* error) {
                 return client.accL(m_accelSpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("VelJ"), [&](QString* error) {
                 return client.velJ(m_velocitySpin->value(), error);
             })
            && ok;
        ok = runCommand(client, QStringLiteral("VelL"), [&](QString* error) {
                 return client.velL(m_velocitySpin->value(), error);
             })
            && ok;
        return ok;
    }

    void runPrepare(bool keepConnectedForPower)
    {
        BusyCursor cursor;
        setRunning(m_prepareStatus);
        auto client = connectedClient(m_prepareStatus);
        if (client == nullptr) {
            setFail(m_prepareStatus);
            return;
        }

        const bool ok = runPrepareWithClient(*client);
        setStatusByBool(m_prepareStatus, ok);
        if (!keepConnectedForPower) {
            runProbeWithClient(*client);
            client->disconnectFromController();
        }
    }

    void runEnable()
    {
        if (!m_confirmPower->isChecked()) {
            appendLog(QStringLiteral("已拦截：上电使能前需要勾选现场安全确认。"));
            setFail(m_enableStatus);
            return;
        }

        BusyCursor cursor;
        setRunning(m_enableStatus);
        auto client = connectedClient(m_enableStatus);
        if (client == nullptr) {
            setFail(m_enableStatus);
            return;
        }

        bool ok = runPrepareWithClient(*client);
        ok = runCommand(*client, QStringLiteral("PowerOn"), [&](QString* error) {
                 return client->powerOn(error);
             })
            && ok;
        ok = runCommand(*client, QStringLiteral("EnableRobot"), [&](QString* error) {
                 return client->enableRobot(error);
             })
            && ok;
        runProbeWithClient(*client);
        setStatusByBool(m_enableStatus, ok);
        client->disconnectFromController();
    }

    void runIoRead()
    {
        BusyCursor cursor;
        setRunning(m_ioStatus);
        auto client = connectedClient(m_ioStatus);
        if (client == nullptr) {
            setFail(m_ioStatus);
            return;
        }

        bool ok = true;
        bool value = false;
        constexpr int index = 1;
        ok = runCommand(*client, QStringLiteral("DI(1)"), [&](QString* error) {
                 return client->digitalInput(index, &value, error);
             })
            && ok;
        appendLog(QStringLiteral("DI1 = %1").arg(value ? QStringLiteral("ON") : QStringLiteral("OFF")));
        ok = runCommand(*client, QStringLiteral("GetDO(1)"), [&](QString* error) {
                 return client->digitalOutput(index, &value, error);
             })
            && ok;
        appendLog(QStringLiteral("DO1 = %1").arg(value ? QStringLiteral("ON") : QStringLiteral("OFF")));
        ok = runCommand(*client, QStringLiteral("ToolDI(1)"), [&](QString* error) {
                 return client->toolDigitalInput(index, &value, error);
             })
            && ok;
        appendLog(QStringLiteral("ToolDI1 = %1").arg(value ? QStringLiteral("ON") : QStringLiteral("OFF")));
        ok = runCommand(*client, QStringLiteral("GetToolDO(1)"), [&](QString* error) {
                 return client->toolDigitalOutput(index, &value, error);
             })
            && ok;
        appendLog(QStringLiteral("ToolDO1 = %1").arg(value ? QStringLiteral("ON") : QStringLiteral("OFF")));

        setStatusByBool(m_ioStatus, ok);
        client->disconnectFromController();
    }

    void fillSmallMoveTarget()
    {
        if (!m_hasLastPose) {
            appendLog(QStringLiteral("请先运行只读体检，拿到当前位置后再填入小幅运动目标。"));
            return;
        }

        DobotPose target = m_lastPose;
        target.z += m_zOffsetSpin->value();
        m_targetPoseEdit->setText(QStringLiteral("%1,%2,%3,%4,%5,%6")
                                      .arg(target.x, 0, 'f', 3)
                                      .arg(target.y, 0, 'f', 3)
                                      .arg(target.z, 0, 'f', 3)
                                      .arg(target.rx, 0, 'f', 3)
                                      .arg(target.ry, 0, 'f', 3)
                                      .arg(target.rz, 0, 'f', 3));
        appendLog(QStringLiteral("已填入小幅运动目标：%1").arg(m_targetPoseEdit->text()));
    }

    void runMotion()
    {
        if (!m_confirmMotion->isChecked()) {
            appendLog(QStringLiteral("已拦截：运动前需要勾选现场安全确认。"));
            setFail(m_motionStatus);
            return;
        }

        QString parseError;
        DobotPose target;
        if (!parsePoseText(m_targetPoseEdit->text(), &target, &parseError)) {
            appendLog(parseError);
            setFail(m_motionStatus);
            return;
        }

        BusyCursor cursor;
        setRunning(m_motionStatus);
        auto client = connectedClient(m_motionStatus);
        if (client == nullptr) {
            setFail(m_motionStatus);
            return;
        }

        DobotMotionOptions options;
        options.userIndex = m_userSpin->value();
        options.toolIndex = m_toolSpin->value();
        options.accelerationPercent = m_accelSpin->value();
        options.velocityPercent = m_velocitySpin->value();
        options.smoothPercent = 0;

        const bool ok = runCommand(*client, QStringLiteral("MovL(pose)"), [&](QString* error) {
            return client->movL(target, options, error);
        });
        runProbeWithClient(*client);
        setStatusByBool(m_motionStatus, ok);
        client->disconnectFromController();
    }

    void saveReport()
    {
        const QString path = QDir::current().filePath(QStringLiteral("dobot_test_report.txt"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            appendLog(QStringLiteral("保存报告失败：%1").arg(file.errorString()));
            return;
        }

        QTextStream stream(&file);
        stream.setEncoding(QStringConverter::Utf8);
        stream << "DOBOT 接口测试报告\n";
        stream << "时间：" << QDateTime::currentDateTime().toString(Qt::ISODate) << "\n";
        stream << "控制器：" << settings().host << ":" << settings().commandPort << "\n\n";
        stream << "网络连接：" << m_connectionStatus->text() << "\n";
        stream << "只读体检：" << m_probeStatus->text() << "\n";
        stream << "低速准备：" << m_prepareStatus->text() << "\n";
        stream << "上电使能：" << m_enableStatus->text() << "\n";
        stream << "IO 读取：" << m_ioStatus->text() << "\n";
        stream << "运动测试：" << m_motionStatus->text() << "\n\n";
        stream << "RobotMode：" << m_modeLabel->text() << "\n";
        stream << "当前位置：" << m_poseLabel->text() << "\n";
        stream << "关节角：" << m_jointLabel->text() << "\n\n";
        stream << "日志：\n" << m_log->toPlainText() << "\n";
        appendLog(QStringLiteral("报告已保存：%1").arg(path));
    }

    void setStatusByBool(QLabel* label, bool ok)
    {
        if (ok) {
            setPass(label);
        } else {
            setFail(label);
        }
    }

    QLineEdit* m_hostEdit {nullptr};
    QSpinBox* m_portSpin {nullptr};
    QSpinBox* m_timeoutSpin {nullptr};
    QSpinBox* m_speedFactorSpin {nullptr};
    QSpinBox* m_accelSpin {nullptr};
    QSpinBox* m_velocitySpin {nullptr};
    QSpinBox* m_userSpin {nullptr};
    QSpinBox* m_toolSpin {nullptr};
    QDoubleSpinBox* m_zOffsetSpin {nullptr};
    QLineEdit* m_targetPoseEdit {nullptr};
    QCheckBox* m_confirmPower {nullptr};
    QCheckBox* m_confirmMotion {nullptr};
    QLabel* m_connectionStatus {nullptr};
    QLabel* m_probeStatus {nullptr};
    QLabel* m_prepareStatus {nullptr};
    QLabel* m_enableStatus {nullptr};
    QLabel* m_ioStatus {nullptr};
    QLabel* m_motionStatus {nullptr};
    QLabel* m_modeLabel {nullptr};
    QLabel* m_poseLabel {nullptr};
    QLabel* m_jointLabel {nullptr};
    QPlainTextEdit* m_log {nullptr};
    DobotPose m_lastPose;
    bool m_hasLastPose {false};
};

}  // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);

    TestPanel panel;
    panel.show();
    return app.exec();
}
