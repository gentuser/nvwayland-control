#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QLocale>
#include <QTranslator>
#include <QIcon>
#include <QStringList>

#include <cstring>

#include "core/ElevatedApply.hpp"
#include "core/GpuTypes.hpp"
#include "core/NvmlBackend.hpp"
#include "ui/MainWindow.hpp"

#include <cctype>
#include <climits>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string helperErrorText(const std::string& message) {
    std::string cleaned = message;
    for (char& c : cleaned) {
        if (c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    return cleaned.empty() ? std::string("operation failed") : cleaned;
}

void replyOk() {
    std::cout << "OK\n" << std::flush;
}

void replyErr(const std::string& message) {
    std::cout << "ERR " << helperErrorText(message) << '\n' << std::flush;
}

void replyResult(const nvwayland::GpuResult& result) {
    if (result.ok) {
        replyOk();
    } else {
        replyErr(result.errorMessage);
    }
}

bool parseHelperInt(const std::string& text, int& value) {
    if (text.empty()) {
        return false;
    }
    try {
        std::size_t pos = 0;
        const long parsed = std::stol(text, &pos);
        if (pos != text.size() || parsed < INT32_MIN || parsed > INT32_MAX) {
            return false;
        }
        value = static_cast<int>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

bool parseHelperDouble(const std::string& text, double& value) {
    if (text.empty()) {
        return false;
    }
    try {
        std::size_t pos = 0;
        value = std::stod(text, &pos);
        return pos == text.size();
    } catch (...) {
        return false;
    }
}

std::string toLowerAscii(std::string text) {
    for (char& c : text) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// Persistent privileged helper: synchronous, line-based protocol over
// std::cin/std::cout, one response line per command. Runs without a GUI
// application (may have no DISPLAY as root). Exits 0 on QUIT or EOF.
int runHelper() {
    nvwayland::NvmlBackend backend;
    if (!backend.isAvailable()) {
        std::cerr << "NVML backend not available\n" << std::flush;
        return 1;
    }

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::vector<std::string> tokens;
        std::string token;
        while (input >> token) {
            tokens.push_back(token);
        }
        if (tokens.empty()) {
            continue;
        }

        const std::string& command = tokens[0];
        const auto arityError = [&command](std::size_t expected) {
            replyErr("wrong number of arguments for " + command + " (expected "
                     + std::to_string(expected) + ")");
        };

        if (command == "PING") {
            if (tokens.size() != 1) {
                arityError(0);
            } else {
                replyOk();
            }
        } else if (command == "SET_CORE_OFFSET") {
            int value = 0;
            if (tokens.size() != 2 || !parseHelperInt(tokens[1], value)) {
                replyErr("SET_CORE_OFFSET requires one integer argument");
            } else {
                replyResult(backend.setCoreClockOffsetMHz(value));
            }
        } else if (command == "SET_MEM_OFFSET") {
            int value = 0;
            if (tokens.size() != 2 || !parseHelperInt(tokens[1], value)) {
                replyErr("SET_MEM_OFFSET requires one integer argument");
            } else {
                replyResult(backend.setMemClockOffsetMHz(value));
            }
        } else if (command == "RESET_OFFSETS") {
            if (tokens.size() != 1) {
                arityError(0);
            } else {
                replyResult(backend.resetClockOffsets());
            }
        } else if (command == "SET_POWER_LIMIT") {
            double value = 0.0;
            if (tokens.size() != 2 || !parseHelperDouble(tokens[1], value)) {
                replyErr("SET_POWER_LIMIT requires one numeric argument");
            } else {
                replyResult(backend.setPowerLimitWatts(value));
            }
        } else if (command == "SET_FAN_SPEED") {
            // SET_FAN_SPEED <percent> (fan 0) or SET_FAN_SPEED <fan> <percent>.
            int fan = 0;
            int percent = 0;
            const bool valid = (tokens.size() == 2 && parseHelperInt(tokens[1], percent))
                || (tokens.size() == 3 && parseHelperInt(tokens[1], fan)
                    && parseHelperInt(tokens[2], percent));
            if (!valid) {
                replyErr("SET_FAN_SPEED requires <percent> or <fan> <percent>");
            } else {
                replyResult(backend.setFanSpeedPercent(fan, percent));
            }
        } else if (command == "RESET_FAN_AUTO") {
            // RESET_FAN_AUTO or RESET_FAN_AUTO <fan>.
            int fan = 0;
            if (tokens.size() == 1) {
                replyResult(backend.resetFanToAuto(fan));
            } else if (tokens.size() == 2 && parseHelperInt(tokens[1], fan)) {
                replyResult(backend.resetFanToAuto(fan));
            } else {
                replyErr("RESET_FAN_AUTO requires at most one integer argument");
            }
        } else if (command == "SET_PERF_MODE") {
            nvwayland::GpuPerfMode mode = nvwayland::GpuPerfMode::Adaptive;
            const std::string name = tokens.size() == 2 ? toLowerAscii(tokens[1]) : std::string();
            if (name == "adaptive") {
                mode = nvwayland::GpuPerfMode::Adaptive;
            } else if (name == "powersaving") {
                mode = nvwayland::GpuPerfMode::PowerSaving;
            } else if (name == "maxperformance") {
                mode = nvwayland::GpuPerfMode::MaxPerformance;
            } else {
                replyErr("SET_PERF_MODE requires adaptive, powersaving, or maxperformance");
                continue;
            }
            replyResult(backend.setPerfMode(mode));
        } else if (command == "SET_PERSISTENCE") {
            if (tokens.size() != 2 || (tokens[1] != "0" && tokens[1] != "1")) {
                replyErr("SET_PERSISTENCE requires 0 or 1");
            } else {
                replyResult(backend.setPersistenceMode(tokens[1] == "1"));
            }
        } else if (command == "RESET_LOCKED_CLOCKS") {
            if (tokens.size() != 1) {
                arityError(0);
            } else {
                replyResult(backend.resetGpuLockedClocks());
            }
        } else if (command == "QUIT") {
            std::cout.flush();
            return 0;
        } else {
            replyErr("unknown command: " + command);
        }
    }
    std::cout.flush();
    return 0;
}

} // namespace

int main(int argc, char* argv[]) {
    // Persistent privileged helper: long-lived line-based session started
    // once under pkexec, without creating a GUI application (may have no
    // DISPLAY as root). See runHelper() above.
    if (argc >= 2 && std::strcmp(argv[1], "--helper") == 0) {
        QCoreApplication app(argc, argv);
        return runHelper();
    }

    // Elevated (root) mode: run a single privileged GPU operation and exit,
    // without creating a GUI application (may have no DISPLAY as root).
    if (argc >= 2 && std::strcmp(argv[1], "--apply") == 0) {
        QCoreApplication app(argc, argv);
        QStringList args;
        for (int i = 2; i < argc; ++i) {
            args.append(QString::fromLocal8Bit(argv[i]));
        }
        std::string error;
        if (!nvwayland::applyElevatedOperation(args, error)) {
            qWarning().noquote() << QString::fromStdString(error);
            return 1;
        }
        return 0;
    }

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("nvwayland-control"));
    app.setOrganizationName(QStringLiteral("nvwayland"));
    app.setDesktopFileName(QStringLiteral("nvwayland-control"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/nvwayland-control.png")));

    QTranslator translator(&app);
    // QLocale overload: filename is the base name ("nvwayland"), the
    // language suffix is derived from the locale, so this looks up
    // :/i18n/nvwayland_it.qm for it_IT. The (filename, directory) overload
    // would instead search for :/i18n/it_IT.qm and never find it.
    if (translator.load(QLocale::system(), QStringLiteral("nvwayland"), QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        app.installTranslator(&translator);
    }

    nvwayland::MainWindow window;
    window.show();
    return app.exec();
}
