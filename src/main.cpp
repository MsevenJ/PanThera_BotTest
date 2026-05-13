#include <QCoreApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QLocale>
#include <QNetworkProxy>
#include <QStringList>
#include <QTextStream>
#include <QVector>

#include <functional>

#include "adapters/dobot/dobot_tcp_client.h"

using panthera::adapters::dobot::DobotCommandResult;
using panthera::adapters::dobot::DobotConnectionSettings;
using panthera::adapters::dobot::DobotControllerClient;
using panthera::adapters::dobot::DobotJointAngles;
using panthera::adapters::dobot::DobotMotionOptions;
using panthera::adapters::dobot::DobotPose;

namespace {

QTextStream out(stdout);
QTextStream err(stderr);

QString robotModeText(int mode)
{
    switch (mode) {
    case 1:
        return QStringLiteral("INIT");
    case 2:
        return QStringLiteral("BRAKE_OPEN");
    case 3:
        return QStringLiteral("POWEROFF");
    case 4:
        return QStringLiteral("DISABLED");
    case 5:
        return QStringLiteral("ENABLE_IDLE");
    case 6:
        return QStringLiteral("BACKDRIVE");
    case 7:
        return QStringLiteral("RUNNING");
    case 8:
        return QStringLiteral("SINGLE_MOVE");
    case 9:
        return QStringLiteral("ERROR");
    case 10:
        return QStringLiteral("PAUSE");
    case 11:
        return QStringLiteral("COLLISION");
    default:
        return QStringLiteral("UNKNOWN");
    }
}

QString resultStatus(const DobotCommandResult& result)
{
    if (result.ok()) {
        return QStringLiteral("PASS");
    }
    if (!result.protocolValid()) {
        return QStringLiteral("PROTOCOL_FAIL");
    }
    return QStringLiteral("ERROR_ID_%1").arg(result.errorId);
}

void printResult(const QString& name, const DobotCommandResult& result, const QString& errorMessage = {})
{
    out << "[" << resultStatus(result) << "] " << name << "\n";
    if (!result.command.isEmpty()) {
        out << "  command: " << result.command << "\n";
    }
    if (!result.payload.isEmpty()) {
        out << "  payload: " << result.payload << "\n";
    }
    if (!result.raw.isEmpty()) {
        out << "  raw: " << result.raw << "\n";
    }
    if (!result.protocolError.isEmpty()) {
        out << "  protocolError: " << result.protocolError << "\n";
    }
    if (!errorMessage.isEmpty()) {
        out << "  error: " << errorMessage << "\n";
    }
    out.flush();
}

bool runStep(const QString& name, const std::function<DobotCommandResult(QString*)>& action)
{
    QString errorMessage;
    const DobotCommandResult result = action(&errorMessage);
    printResult(name, result, errorMessage);
    return result.ok();
}

bool parseIntOption(const QCommandLineParser& parser, const QString& name, int* value)
{
    bool ok = false;
    const int parsed = parser.value(name).toInt(&ok);
    if (!ok) {
        err << "Invalid integer for --" << name << ": " << parser.value(name) << "\n";
        return false;
    }
    *value = parsed;
    return true;
}

bool parseDoubleOption(const QCommandLineParser& parser, const QString& name, double* value)
{
    bool ok = false;
    const double parsed = QLocale::c().toDouble(parser.value(name), &ok);
    if (!ok) {
        err << "Invalid number for --" << name << ": " << parser.value(name) << "\n";
        return false;
    }
    *value = parsed;
    return true;
}

bool parseDoubles(const QString& text, int expectedCount, QVector<double>* values)
{
    const QStringList parts = text.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.size() != expectedCount) {
        err << "Expected " << expectedCount << " comma-separated values, got: " << text << "\n";
        return false;
    }

    QVector<double> parsed;
    parsed.reserve(expectedCount);
    for (const QString& part : parts) {
        bool ok = false;
        const double value = QLocale::c().toDouble(part.trimmed(), &ok);
        if (!ok) {
            err << "Invalid number in list: " << part << "\n";
            return false;
        }
        parsed.push_back(value);
    }

    *values = parsed;
    return true;
}

bool parsePose(const QString& text, DobotPose* pose)
{
    QVector<double> values;
    if (!parseDoubles(text, 6, &values)) {
        return false;
    }
    *pose = DobotPose {values[0], values[1], values[2], values[3], values[4], values[5]};
    return true;
}

bool parseJoints(const QString& text, DobotJointAngles* joints)
{
    QVector<double> values;
    if (!parseDoubles(text, 6, &values)) {
        return false;
    }
    *joints = DobotJointAngles {values[0], values[1], values[2], values[3], values[4], values[5]};
    return true;
}

bool parseOnOff(const QString& value, bool* on)
{
    const QString normalized = value.trimmed().toLower();
    if (normalized == QStringLiteral("1") || normalized == QStringLiteral("on") || normalized == QStringLiteral("true")) {
        *on = true;
        return true;
    }
    if (normalized == QStringLiteral("0") || normalized == QStringLiteral("off") || normalized == QStringLiteral("false")) {
        *on = false;
        return true;
    }
    err << "Expected on/off, true/false, or 1/0. Got: " << value << "\n";
    return false;
}

DobotMotionOptions motionOptionsFromParser(const QCommandLineParser& parser, bool* ok)
{
    DobotMotionOptions options;
    *ok = true;

    if (parser.isSet(QStringLiteral("user"))) {
        *ok = parseIntOption(parser, QStringLiteral("user"), &options.userIndex) && *ok;
    }
    if (parser.isSet(QStringLiteral("tool"))) {
        *ok = parseIntOption(parser, QStringLiteral("tool"), &options.toolIndex) && *ok;
    }
    if (parser.isSet(QStringLiteral("accel"))) {
        *ok = parseIntOption(parser, QStringLiteral("accel"), &options.accelerationPercent) && *ok;
    }
    if (parser.isSet(QStringLiteral("velocity"))) {
        *ok = parseIntOption(parser, QStringLiteral("velocity"), &options.velocityPercent) && *ok;
    }
    if (parser.isSet(QStringLiteral("smooth"))) {
        *ok = parseIntOption(parser, QStringLiteral("smooth"), &options.smoothPercent) && *ok;
    }
    if (parser.isSet(QStringLiteral("speed"))) {
        *ok = parseDoubleOption(parser, QStringLiteral("speed"), &options.speedMmPerSecond) && *ok;
    }
    if (parser.isSet(QStringLiteral("radius"))) {
        *ok = parseDoubleOption(parser, QStringLiteral("radius"), &options.radiusMm) && *ok;
    }

    return options;
}

bool requireFlag(const QCommandLineParser& parser, const QString& flag, const QString& mode)
{
    if (parser.isSet(flag)) {
        return true;
    }
    err << "Refusing to run mode '" << mode << "' without --" << flag << ".\n";
    return false;
}

bool runProbe(DobotControllerClient& client)
{
    bool allOk = true;

    int mode = 0;
    allOk = runStep(QStringLiteral("RobotMode"), [&](QString* error) {
        return client.robotMode(&mode, error);
    }) && allOk;
    if (mode != 0) {
        out << "  decoded mode: " << mode << " (" << robotModeText(mode) << ")\n";
    }

    DobotPose pose;
    allOk = runStep(QStringLiteral("GetPose"), [&](QString* error) {
        return client.getPose(&pose, error);
    }) && allOk;
    out << "  pose: x=" << pose.x << ", y=" << pose.y << ", z=" << pose.z << ", rx=" << pose.rx
        << ", ry=" << pose.ry << ", rz=" << pose.rz << "\n";

    DobotJointAngles joints;
    allOk = runStep(QStringLiteral("GetAngle"), [&](QString* error) {
        return client.getAngle(&joints, error);
    }) && allOk;
    out << "  joints: j1=" << joints.j1 << ", j2=" << joints.j2 << ", j3=" << joints.j3 << ", j4=" << joints.j4
        << ", j5=" << joints.j5 << ", j6=" << joints.j6 << "\n";

    qint64 commandId = 0;
    allOk = runStep(QStringLiteral("GetCurrentCommandID"), [&](QString* error) {
        return client.getCurrentCommandId(&commandId, error);
    }) && allOk;
    out << "  current command id: " << commandId << "\n";

    return allOk;
}

bool runIoRead(DobotControllerClient& client, int index)
{
    bool allOk = true;
    bool value = false;

    allOk = runStep(QStringLiteral("DI"), [&](QString* error) {
        return client.digitalInput(index, &value, error);
    }) && allOk;
    out << "  DI(" << index << "): " << (value ? "on" : "off") << "\n";

    allOk = runStep(QStringLiteral("GetDO"), [&](QString* error) {
        return client.digitalOutput(index, &value, error);
    }) && allOk;
    out << "  GetDO(" << index << "): " << (value ? "on" : "off") << "\n";

    allOk = runStep(QStringLiteral("ToolDI"), [&](QString* error) {
        return client.toolDigitalInput(index, &value, error);
    }) && allOk;
    out << "  ToolDI(" << index << "): " << (value ? "on" : "off") << "\n";

    allOk = runStep(QStringLiteral("GetToolDO"), [&](QString* error) {
        return client.toolDigitalOutput(index, &value, error);
    }) && allOk;
    out << "  GetToolDO(" << index << "): " << (value ? "on" : "off") << "\n";

    return allOk;
}

bool runPrepare(DobotControllerClient& client, const QCommandLineParser& parser)
{
    if (!requireFlag(parser, QStringLiteral("allow-control"), QStringLiteral("prepare"))) {
        return false;
    }

    bool allOk = true;
    allOk = runStep(QStringLiteral("RequestControl"), [&](QString* error) {
        return client.requestControl(error);
    }) && allOk;
    allOk = runStep(QStringLiteral("ClearError"), [&](QString* error) {
        return client.clearError(error);
    }) && allOk;

    if (parser.isSet(QStringLiteral("power-on")) || parser.isSet(QStringLiteral("enable"))) {
        if (!requireFlag(parser, QStringLiteral("allow-power"), QStringLiteral("prepare power/enable"))) {
            return false;
        }
    }

    if (parser.isSet(QStringLiteral("power-on"))) {
        allOk = runStep(QStringLiteral("PowerOn"), [&](QString* error) {
            return client.powerOn(error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("speed-factor"))) {
        int ratio = 0;
        if (!parseIntOption(parser, QStringLiteral("speed-factor"), &ratio)) {
            return false;
        }
        allOk = runStep(QStringLiteral("SpeedFactor"), [&](QString* error) {
            return client.speedFactor(ratio, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("user"))) {
        int userIndex = 0;
        if (!parseIntOption(parser, QStringLiteral("user"), &userIndex)) {
            return false;
        }
        allOk = runStep(QStringLiteral("User"), [&](QString* error) {
            return client.user(userIndex, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("tool"))) {
        int toolIndex = 0;
        if (!parseIntOption(parser, QStringLiteral("tool"), &toolIndex)) {
            return false;
        }
        allOk = runStep(QStringLiteral("Tool"), [&](QString* error) {
            return client.tool(toolIndex, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("accel"))) {
        int ratio = 0;
        if (!parseIntOption(parser, QStringLiteral("accel"), &ratio)) {
            return false;
        }
        allOk = runStep(QStringLiteral("AccJ"), [&](QString* error) {
            return client.accJ(ratio, error);
        }) && allOk;
        allOk = runStep(QStringLiteral("AccL"), [&](QString* error) {
            return client.accL(ratio, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("velocity"))) {
        int ratio = 0;
        if (!parseIntOption(parser, QStringLiteral("velocity"), &ratio)) {
            return false;
        }
        allOk = runStep(QStringLiteral("VelJ"), [&](QString* error) {
            return client.velJ(ratio, error);
        }) && allOk;
        allOk = runStep(QStringLiteral("VelL"), [&](QString* error) {
            return client.velL(ratio, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("enable"))) {
        if (parser.isSet(QStringLiteral("load-kg"))) {
            double loadKg = 0.0;
            if (!parseDoubleOption(parser, QStringLiteral("load-kg"), &loadKg)) {
                return false;
            }
            allOk = runStep(QStringLiteral("EnableRobot(load)"), [&](QString* error) {
                return client.enableRobot(loadKg, error);
            }) && allOk;
        } else {
            allOk = runStep(QStringLiteral("EnableRobot"), [&](QString* error) {
                return client.enableRobot(error);
            }) && allOk;
        }
    }

    return allOk;
}

bool runIoWrite(DobotControllerClient& client, const QCommandLineParser& parser)
{
    if (!requireFlag(parser, QStringLiteral("allow-output"), QStringLiteral("io-write"))) {
        return false;
    }

    int index = 1;
    if (parser.isSet(QStringLiteral("io-index")) && !parseIntOption(parser, QStringLiteral("io-index"), &index)) {
        return false;
    }

    bool allOk = true;
    if (parser.isSet(QStringLiteral("set-do"))) {
        bool on = false;
        if (!parseOnOff(parser.value(QStringLiteral("set-do")), &on)) {
            return false;
        }
        allOk = runStep(QStringLiteral("DOInstant"), [&](QString* error) {
            return client.setDigitalOutputInstant(index, on, error);
        }) && allOk;
    }

    if (parser.isSet(QStringLiteral("set-tool-do"))) {
        bool on = false;
        if (!parseOnOff(parser.value(QStringLiteral("set-tool-do")), &on)) {
            return false;
        }
        allOk = runStep(QStringLiteral("ToolDOInstant"), [&](QString* error) {
            return client.setToolDigitalOutputInstant(index, on, error);
        }) && allOk;
    }

    if (!parser.isSet(QStringLiteral("set-do")) && !parser.isSet(QStringLiteral("set-tool-do"))) {
        err << "io-write mode needs --set-do or --set-tool-do.\n";
        return false;
    }

    return allOk;
}

bool runMove(DobotControllerClient& client, const QCommandLineParser& parser)
{
    if (!requireFlag(parser, QStringLiteral("allow-motion"), QStringLiteral("move"))) {
        return false;
    }

    bool optionsOk = true;
    const DobotMotionOptions options = motionOptionsFromParser(parser, &optionsOk);
    if (!optionsOk) {
        return false;
    }

    const QString motion = parser.value(QStringLiteral("motion")).trimmed().toLower();
    if (parser.isSet(QStringLiteral("target-joint"))) {
        DobotJointAngles joints;
        if (!parseJoints(parser.value(QStringLiteral("target-joint")), &joints)) {
            return false;
        }
        if (motion == QStringLiteral("movj")) {
            return runStep(QStringLiteral("MovJ(joint)"), [&](QString* error) {
                return client.movJ(joints, options, error);
            });
        }
        if (motion == QStringLiteral("movl")) {
            return runStep(QStringLiteral("MovL(joint)"), [&](QString* error) {
                return client.movL(joints, options, error);
            });
        }
    } else if (parser.isSet(QStringLiteral("target-pose"))) {
        DobotPose pose;
        if (!parsePose(parser.value(QStringLiteral("target-pose")), &pose)) {
            return false;
        }
        if (motion == QStringLiteral("movj")) {
            return runStep(QStringLiteral("MovJ(pose)"), [&](QString* error) {
                return client.movJ(pose, options, error);
            });
        }
        if (motion == QStringLiteral("movl")) {
            return runStep(QStringLiteral("MovL(pose)"), [&](QString* error) {
                return client.movL(pose, options, error);
            });
        }
    } else {
        err << "move mode needs --target-pose or --target-joint.\n";
        return false;
    }

    err << "--motion must be movl or movj.\n";
    return false;
}

bool runRaw(DobotControllerClient& client, const QCommandLineParser& parser)
{
    if (!requireFlag(parser, QStringLiteral("allow-raw"), QStringLiteral("raw"))) {
        return false;
    }
    if (!parser.isSet(QStringLiteral("raw"))) {
        err << "raw mode needs --raw \"Command(...)\".\n";
        return false;
    }

    const QString command = parser.value(QStringLiteral("raw"));
    return runStep(QStringLiteral("RawCommand"), [&](QString* error) {
        return client.rawCommand(command, error);
    });
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("dobot_interface_test"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Standalone DOBOT TCP/IP interface test for PanTheraSys."));
    parser.addHelpOption();
    parser.addVersionOption();

    parser.addOptions({
        {QStringLiteral("host"), QStringLiteral("DOBOT controller host."), QStringLiteral("host"), QStringLiteral("192.168.5.1")},
        {QStringLiteral("port"), QStringLiteral("Dashboard command port."), QStringLiteral("port"), QStringLiteral("29999")},
        {QStringLiteral("timeout-ms"), QStringLiteral("Socket timeout in milliseconds."), QStringLiteral("ms"), QStringLiteral("3000")},
        {QStringLiteral("mode"), QStringLiteral("probe, io-read, prepare, io-write, move, raw."), QStringLiteral("mode"), QStringLiteral("probe")},
        {QStringLiteral("io-index"), QStringLiteral("DI/DO/ToolDI/ToolDO index."), QStringLiteral("index"), QStringLiteral("1")},
        {QStringLiteral("set-do"), QStringLiteral("Set controller DOInstant at --io-index to on/off."), QStringLiteral("onoff")},
        {QStringLiteral("set-tool-do"), QStringLiteral("Set tool ToolDOInstant at --io-index to on/off."), QStringLiteral("onoff")},
        {QStringLiteral("raw"), QStringLiteral("Raw DOBOT command string for raw mode."), QStringLiteral("command")},
        {QStringLiteral("motion"), QStringLiteral("Motion command: movl or movj."), QStringLiteral("motion"), QStringLiteral("movl")},
        {QStringLiteral("target-pose"), QStringLiteral("Pose target: x,y,z,rx,ry,rz."), QStringLiteral("csv")},
        {QStringLiteral("target-joint"), QStringLiteral("Joint target: j1,j2,j3,j4,j5,j6."), QStringLiteral("csv")},
        {QStringLiteral("user"), QStringLiteral("User coordinate index."), QStringLiteral("index")},
        {QStringLiteral("tool"), QStringLiteral("Tool coordinate index."), QStringLiteral("index")},
        {QStringLiteral("accel"), QStringLiteral("Acceleration percent for AccJ/AccL or motion option a."), QStringLiteral("percent")},
        {QStringLiteral("velocity"), QStringLiteral("Velocity percent for VelJ/VelL or motion option v."), QStringLiteral("percent")},
        {QStringLiteral("smooth"), QStringLiteral("Motion smooth percent cp."), QStringLiteral("percent")},
        {QStringLiteral("speed"), QStringLiteral("Linear motion absolute speed in mm/s."), QStringLiteral("mmps")},
        {QStringLiteral("radius"), QStringLiteral("Linear motion transition radius r in mm."), QStringLiteral("mm")},
        {QStringLiteral("speed-factor"), QStringLiteral("Global SpeedFactor percent."), QStringLiteral("percent")},
        {QStringLiteral("load-kg"), QStringLiteral("EnableRobot load in kg."), QStringLiteral("kg")},
    });

    parser.addOptions({
        {QStringLiteral("allow-control"), QStringLiteral("Allow control-mode and parameter-changing commands.")},
        {QStringLiteral("allow-power"), QStringLiteral("Allow PowerOn and EnableRobot.")},
        {QStringLiteral("allow-output"), QStringLiteral("Allow DOInstant and ToolDOInstant writes.")},
        {QStringLiteral("allow-motion"), QStringLiteral("Allow MovJ/MovL motion commands.")},
        {QStringLiteral("allow-raw"), QStringLiteral("Allow an arbitrary raw command.")},
        {QStringLiteral("power-on"), QStringLiteral("Run PowerOn in prepare mode.")},
        {QStringLiteral("enable"), QStringLiteral("Run EnableRobot in prepare mode.")},
    });

    const QStringList arguments = QCoreApplication::arguments();
    if (arguments.contains(QStringLiteral("--help")) || arguments.contains(QStringLiteral("-h"))
        || arguments.contains(QStringLiteral("/?"))) {
        out << parser.helpText();
        return 0;
    }
    if (arguments.contains(QStringLiteral("--version")) || arguments.contains(QStringLiteral("-v"))) {
        out << QCoreApplication::applicationName() << " " << QCoreApplication::applicationVersion() << "\n";
        return 0;
    }

    parser.process(app);

    int port = 0;
    int timeoutMs = 0;
    if (!parseIntOption(parser, QStringLiteral("port"), &port) || !parseIntOption(parser, QStringLiteral("timeout-ms"), &timeoutMs)) {
        return 2;
    }

    DobotConnectionSettings settings;
    settings.host = parser.value(QStringLiteral("host"));
    settings.commandPort = static_cast<quint16>(port);
    settings.timeoutMs = timeoutMs;

    out << "Connecting to DOBOT " << settings.host << ":" << settings.commandPort << " timeout=" << settings.timeoutMs << "ms\n";

    DobotControllerClient client(settings);
    QString connectError;
    if (!client.connectToController(&connectError)) {
        err << "Connection failed: " << connectError << "\n";
        return 1;
    }
    out << "Connected.\n";

    const QString mode = parser.value(QStringLiteral("mode")).trimmed().toLower();
    bool ok = false;
    if (mode == QStringLiteral("probe")) {
        ok = runProbe(client);
    } else if (mode == QStringLiteral("io-read")) {
        int index = 1;
        if (!parseIntOption(parser, QStringLiteral("io-index"), &index)) {
            return 2;
        }
        ok = runProbe(client) && runIoRead(client, index);
    } else if (mode == QStringLiteral("prepare")) {
        ok = runPrepare(client, parser) && runProbe(client);
    } else if (mode == QStringLiteral("io-write")) {
        ok = runIoWrite(client, parser) && runIoRead(client, parser.value(QStringLiteral("io-index")).toInt());
    } else if (mode == QStringLiteral("move")) {
        ok = runMove(client, parser);
        runProbe(client);
    } else if (mode == QStringLiteral("raw")) {
        ok = runRaw(client, parser);
    } else {
        err << "Unknown --mode: " << mode << "\n";
        return 2;
    }

    client.disconnectFromController();
    out << (ok ? "Overall: PASS\n" : "Overall: CHECK OUTPUT\n");
    return ok ? 0 : 1;
}
