#include <ncurses.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// ── Color pairs ───────────────────────────────────────────────────────────────
#define C_NORMAL  1   // green / black  – base text
#define C_BRIGHT  2   // green / black  – used with A_BOLD for bright green
#define C_WARN    3   // yellow / black
#define C_CRIT    4   // red / black
#define C_ACCENT  5   // cyan / black
#define C_DIM     6   // green / black  – used with A_DIM

// ── Globals ───────────────────────────────────────────────────────────────────
static bool       g_running = true;
static std::mt19937 g_rng(
    (unsigned)std::chrono::steady_clock::now().time_since_epoch().count());

static float randF(float lo, float hi) {
    return lo + (hi - lo) * (g_rng() / (float)g_rng.max());
}
static int randI(int lo, int hi) {
    return lo + (int)(g_rng() % (unsigned)(hi - lo + 1));
}

// ── Helpers ───────────────────────────────────────────────────────────────────
static std::string ts_now() {
    auto now = std::chrono::system_clock::now();
    auto t   = std::chrono::system_clock::to_time_t(now);
    auto ms  = std::chrono::duration_cast<std::chrono::milliseconds>(
                   now.time_since_epoch()) % 1000;
    std::tm* tm = std::localtime(&t);
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%03lld",
                  tm->tm_hour, tm->tm_min, tm->tm_sec, (long long)ms.count());
    return buf;
}

static std::string stardate() {
    auto now = std::chrono::system_clock::now();
    long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                       now.time_since_epoch()).count();
    double sd = 2247.0 + std::fmod((double)ms / 864000.0, 999.0);
    std::ostringstream o;
    o << std::fixed << std::setprecision(3) << sd;
    return o.str();
}

// ── Data structures ───────────────────────────────────────────────────────────
struct Subsystem {
    const char* name;
    float value, target, jitter, minV, maxV;
    const char* unit;   // "%", "K", "G"
    int sev;            // 0=ok 1=warn 2=crit
};

struct LogEntry { std::string ts, src, msg; int sev; };

struct Hyperdrive {
    float fieldStrength   = 0.f;
    float quantumCohesion = 84.2f;
    float darkMatter      = 67.3f;
    float coreTemp        = 4200.f;
    float jumpRange       = 12.7f;
    float tachyonFlux     = 847.f;
    float readiness       = 0.f;
    bool  engaged         = false;
    const char* status    = "STANDBY";
};

struct LifeSupport {
    float o2Pct       = 21.3f;
    float co2Ppm      = 412.f;
    float pressureKPa = 101.3f;
    float tempC       = 21.4f;
    float humidity    = 44.8f;
    float radUsvhr    = 2.4f;
    int   crewOnline  = 6;
    int   crewTotal   = 6;
    const char* status = "NOMINAL";
};

enum IncidentType {
    INC_NONE = 0,
    INC_SOLAR_FLARE,
    INC_COOLANT_LEAK,
    INC_HULL_BREACH,
    INC_SENSOR_GHOST,
};

struct Incident {
    IncidentType type = INC_NONE;
    int ticksLeft = 0;
    int nextPulseTick = 0;
    const char* label = "";
    const char* source = "";
    int severity = 0;
};

enum IFFStatus {
    IFF_FRIENDLY = 0,
    IFF_UNKNOWN,
    IFF_HOSTILE,
};

struct Contact {
    std::string name;
    float distanceLy = 0.f;
    float velocityC = 0.f;
    int threat = 0;
    float weaponsLock = 0.f;
    IFFStatus iff = IFF_UNKNOWN;
};

struct PowerRouting {
    int shields = 28;
    int engines = 24;
    int weapons = 22;
    int lifeSupport = 26;
};

struct DamageZone {
    std::string code;
    std::string label;
    int severity = 0;
    int repairNeed = 0;
    bool active = false;
};

struct CrewStatus {
    int casualties = 0;
    int injuries = 0;
    int medbayLoad = 6;
    float efficiency = 100.f;
};

struct RepairOrder {
    std::string targetCode;
    int priority = 2;
};

struct RepairTeam {
    std::string name;
    std::string targetCode;
    int etaTicks = 0;
    int priority = 0;
    bool active = false;
};

static std::vector<Subsystem> g_sys;
static std::deque<LogEntry>   g_log;
static Hyperdrive             g_hd;
static LifeSupport            g_ls;
static Incident               g_incident;
static std::vector<Contact>   g_contacts;
static PowerRouting           g_power;
static std::vector<DamageZone> g_damage;
static CrewStatus             g_crew;
static std::deque<RepairOrder> g_repairQueue;
static std::vector<RepairTeam> g_repairTeams;
static int                    g_glitch = 0;
static int                    g_tick   = 0;
static int                    g_nextLogTick = 8;
static int                    g_nextIncidentTick = 120;
static int                    g_logBurstRemaining = 0;
static int                    g_lastWarnToneTick = -999;
static int                    g_lastCritToneTick = -999;
static int                    g_pendingBeeps = 0;
static long long              g_nextBeepAtMs = 0;
static bool                   g_jumpReadyTonePlayed = false;
static int                    g_flashTicks = 0;
static bool                   g_audioMuted = false;
enum InputMode {
    INPUT_NONE = 0,
    INPUT_LOG,
    INPUT_PA_ANNOUNCE,
};
static InputMode              g_inputMode = INPUT_NONE;
static std::string            g_inputBuf;
static bool                   g_paDialogVisible = false;
static std::string            g_paMessage;

static void addAlertLog(const char* src, const char* msg, int sev);

struct CommandInfo {
    const char* name;
    const char* description;
};

static const CommandInfo g_commands[] = {
    {"pa", "Create a shipwide public announcement"},
    {"status", "Summarize ship condition and current alert state"},
    {"scan", "Run a sector scan and report nearby activity"},
    {"contacts", "Show tracked contacts and threat data"},
    {"divert power shields", "Route extra power to shields"},
    {"divert power engines", "Route extra power to engines"},
    {"divert power weapons", "Route extra power to weapons"},
    {"divert power life support", "Route extra power to life support"},
    {"balance power", "Return power routing to balanced output"},
    {"dispatch repair reactor", "Queue engineers for reactor coolant damage"},
    {"dispatch repair shields", "Queue engineers for shield emitter damage"},
    {"dispatch repair hull", "Queue engineers for hull breach response"},
    {"dispatch repair nav", "Queue engineers for sensor/nav faults"},
    {"mute", "Toggle audible alarms on or off"},
};

// ── Init ──────────────────────────────────────────────────────────────────────
static void initSystems() {
    g_sys = {
        {"HULL INTEGRITY",  87.3f, 95.f,  0.15f,  0.f,100.f, "%", 0},
        {"SHIELD MATRIX",  100.0f,100.f,  0.30f,  0.f,100.f, "%", 0},
        {"LIFE SUPPORT",    98.1f, 99.f,  0.05f, 85.f,100.f, "%", 0},
        {"POWER CORE",      71.4f, 80.f,  1.20f, 40.f,100.f, "%", 1},
        {"ENGINE THRUST",   93.7f, 90.f,  0.60f, 60.f,100.f, "%", 0},
        {"REACTOR TEMP",  2847.f,2800.f, 12.00f,2200.f,4800.f,"K", 0},
        {"O2 RECYCLER",     99.2f, 99.f,  0.08f, 90.f,100.f, "%", 0},
        {"GRAV PLATING",     1.00f, 1.0f, 0.01f,  0.8f, 1.2f,"G", 0},
        {"COMMS ARRAY",     88.5f, 90.f,  0.80f, 60.f,100.f, "%", 0},
        {"NAV COMPUTER",   100.0f,100.f,  0.00f,100.f,100.f, "%", 0},
    };
}

static void initTacticalState() {
    g_contacts = {
        {"CIV-441", 3.8f, 0.12f, 8, 0.f, IFF_FRIENDLY},
        {"DRIFT-9", 6.4f, 0.03f, 18, 4.f, IFF_UNKNOWN},
        {"VX-113", 11.7f, 0.28f, 36, 9.f, IFF_UNKNOWN},
    };

    g_power = {};
    g_damage = {
        {"deckc", "Deck C breach", 0, 0, false},
        {"shields", "Port shield emitter failure", 0, 0, false},
        {"reactor", "Reactor coolant loop B offline", 0, 0, false},
        {"nav", "Sensor lattice desync", 0, 0, false},
    };
    g_crew = {};
    g_repairQueue.clear();
    g_repairTeams = {
        {"ENG-A", "", 0, 0, false},
        {"ENG-B", "", 0, 0, false},
    };
}

static const char* iffLabel(IFFStatus iff) {
    switch (iff) {
    case IFF_FRIENDLY: return "FRIEND";
    case IFF_HOSTILE:  return "HOSTILE";
    default:           return "UNKNOWN";
    }
}

static DamageZone* findDamage(const std::string& code) {
    for (auto& zone : g_damage) {
        if (zone.code == code) return &zone;
    }
    return nullptr;
}

static void activateDamage(const std::string& code, int severity, int repairNeed, const char* source, const char* msg) {
    if (DamageZone* zone = findDamage(code)) {
        zone->active = true;
        zone->severity = std::max(zone->severity, severity);
        zone->repairNeed = std::max(zone->repairNeed, repairNeed);
    }
    if (msg && *msg) addAlertLog(source, msg, severity >= 3 ? 2 : 1);
}

static int activeDamageCount() {
    int count = 0;
    for (const auto& zone : g_damage) if (zone.active) count++;
    return count;
}

static void addLog(const char* src, const char* msg, int sev = 0) {
    g_log.push_front({ts_now(), src, msg, sev});
    if (g_log.size() > 80) g_log.pop_back();
}

static void queueBeeps(int count) {
    if (g_audioMuted) return;
    g_pendingBeeps = std::min(6, g_pendingBeeps + count);
}

static void addAlertLog(const char* src, const char* msg, int sev) {
    addLog(src, msg, sev);
    g_flashTicks = std::max(g_flashTicks, sev >= 2 ? 4 : 2);
    if (sev >= 2) {
        if (g_tick - g_lastCritToneTick > 4) {
            queueBeeps(2);
            g_lastCritToneTick = g_tick;
        }
    } else if (sev == 1) {
        if (g_tick - g_lastWarnToneTick > 6) {
            queueBeeps(1);
            g_lastWarnToneTick = g_tick;
        }
    }
}

static Subsystem* findSystem(const char* name) {
    for (auto& s : g_sys) {
        if (std::strcmp(s.name, name) == 0) return &s;
    }
    return nullptr;
}

static void nudgeSystem(const char* name, float delta) {
    if (Subsystem* s = findSystem(name)) {
        s->value = std::clamp(s->value + delta, s->minV, s->maxV);
    }
}

static void triggerIncident();
static void updateIncident();
static void pumpAudio(long long nowMs);
static void toggleAudioMute();
static bool executeSlashCommand(const std::string& cmd);
static void initTacticalState();
static void updateContacts();
static void updatePowerRouting();
static void updateDamageControl();
static void updateCrewStatus();
static void updateRepairTeams();
static const char* iffLabel(IFFStatus iff);
static DamageZone* findDamage(const std::string& code);

static void initLog() {
    addLog("SYSCORE", "Control bridge systems online");
    addLog("SYSCORE", "Initializing subsystem diagnostics...");
    addLog("LIFECTR", "Life support nominal - O2 at 21.3%");
    addLog("NAVCORE", "Navigation lock acquired - Sector ALPHA-9");
    addLog("ENGCTRL", "Main engines at 93.7% thrust capacity");
    addLog("PWRCORE", "WARNING: Power fluctuation in relay 7G", 1);
    addLog("SHLDMGR", "Shield harmonics calibrated successfully");
    addLog("REACTOR", "Quantum reactor stable at 2847K");
    addLog("HYPDRV ", "Hyperdrive core entering standby mode");
    addLog("COMMSYS", "Long-range comms array active");
    addLog("SYSCORE", "All systems nominal. Awaiting orders, Commander.");
}

static void toggleAudioMute() {
    g_audioMuted = !g_audioMuted;
    g_pendingBeeps = 0;
    addLog("ALARM  ", g_audioMuted
        ? "Audible alarms muted. Visual alert cues remain active."
        : "Audible alarms restored.");
    if (!g_audioMuted) queueBeeps(1);
}

static bool startsWith(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

static void setPowerFocus(const std::string& target) {
    g_power = {24, 24, 24, 28};
    if (target == "shields") {
        g_power = {40, 18, 18, 24};
        addLog("PWRCORE", "Power routing updated: shield matrix prioritized.");
    } else if (target == "engines") {
        g_power = {20, 42, 16, 22};
        addLog("PWRCORE", "Power routing updated: propulsion feed boosted.");
    } else if (target == "weapons") {
        g_power = {18, 20, 40, 22};
        addLog("PWRCORE", "Power routing updated: tactical capacitors prioritized.");
    } else if (target == "life support") {
        g_power = {20, 18, 16, 46};
        addLog("PWRCORE", "Power routing updated: life support reserves reinforced.");
    } else {
        addLog("PWRCORE", "Power routing normalized across all primary buses.");
    }
}

static bool queueRepairOrder(const std::string& code, int priority) {
    DamageZone* zone = findDamage(code);
    if (!zone || !zone->active) return false;

    for (const auto& order : g_repairQueue)
        if (order.targetCode == code) return true;
    for (const auto& team : g_repairTeams)
        if (team.active && team.targetCode == code) return true;

    g_repairQueue.push_back({code, priority});
    std::stable_sort(g_repairQueue.begin(), g_repairQueue.end(),
                     [](const RepairOrder& a, const RepairOrder& b) {
                         return a.priority < b.priority;
                     });
    std::ostringstream o;
    o << "Repair order queued for " << zone->label << " (P" << priority << ").";
    addLog("DAMAGE ", o.str().c_str(), priority == 1 ? 1 : 0);
    return true;
}

static bool executeSlashCommand(const std::string& cmd) {
    if (cmd == "pa") {
        addLog("CMDR   ", "PA routing requested. Awaiting announcement text...");
        g_inputMode = INPUT_PA_ANNOUNCE;
        g_inputBuf.clear();
        return true;
    }

    if (cmd == "mute") {
        toggleAudioMute();
        return true;
    }

    if (cmd == "status") {
        int warnCount = 0;
        int critCount = 0;
        for (const auto& s : g_sys) {
            if (s.sev == 2) critCount++;
            else if (s.sev == 1) warnCount++;
        }

        std::ostringstream o;
        o << "Status: "
          << critCount << " critical, "
          << warnCount << " warning, "
          << activeDamageCount() << " damage zones, "
          << g_repairQueue.size() << " queued repairs, "
          << (g_incident.type != INC_NONE ? g_incident.label : "no active incident")
          << ". Hyperdrive " << g_hd.status << ".";
        addLog("SYSCORE", o.str().c_str(), critCount > 0 ? 2 : (warnCount > 0 ? 1 : 0));
        return true;
    }

    if (cmd == "contacts") {
        for (size_t i = 0; i < g_contacts.size() && i < 3; i++) {
            const auto& c = g_contacts[i];
            std::ostringstream o;
            o << c.name << " " << std::fixed << std::setprecision(1)
              << c.distanceLy << "ly v=" << c.velocityC << "c threat=" << c.threat
              << " lock=" << (int)c.weaponsLock << "% " << iffLabel(c.iff);
            addLog("TACTIC ", o.str().c_str(), c.iff == IFF_HOSTILE ? 1 : 0);
        }
        return true;
    }

    if (cmd == "scan") {
        static const char* scanResults[] = {
            "Sector scan complete. No hostile signatures detected.",
            "Long-range sensors report faint debris field off port bow.",
            "Passive scan shows residual ion trail crossing sector boundary.",
            "Thermal bloom detected near relay shadow. Recommend caution.",
            "Short-range lidar marks an abandoned cargo spindle drifting nearby.",
        };
        int sev = randI(0, 99) < 18 ? 1 : 0;
        addLog("NAVCORE", scanResults[randI(0, 4)], sev);
        for (auto& c : g_contacts) {
            if (c.iff == IFF_UNKNOWN && randI(0, 99) < 35) {
                c.iff = randI(0, 99) < 28 ? IFF_HOSTILE : IFF_FRIENDLY;
                c.weaponsLock = std::max(c.weaponsLock, randF(2.f, 24.f));
            }
        }
        if (sev == 1) addAlertLog("SENSOR ", "Anomalous reading flagged during sector scan.", 1);
        return true;
    }

    if (startsWith(cmd, "divert power ")) {
        std::string target = cmd.substr(std::strlen("divert power "));
        if (target == "shields" || target == "engines" || target == "weapons" || target == "life support") {
            setPowerFocus(target);
        } else {
            addLog("PWRCORE", "Unknown power routing target. Use shields, engines, weapons, or life support.", 1);
        }
        return true;
    }

    if (cmd == "balance power") {
        setPowerFocus("balance");
        return true;
    }

    if (startsWith(cmd, "dispatch repair ")) {
        std::string target = cmd.substr(std::strlen("dispatch repair "));
        bool ok = false;
        if (target == "reactor") ok = queueRepairOrder("reactor", 1);
        else if (target == "shields") ok = queueRepairOrder("shields", 2);
        else if (target == "hull") ok = queueRepairOrder("deckc", 1);
        else if (target == "nav") ok = queueRepairOrder("nav", 2);

        if (!ok) {
            addLog("DAMAGE ", "No matching active damage for that repair order.", 1);
        }
        return true;
    }

    if (!cmd.empty()) {
        std::ostringstream o;
        o << "Unknown function '/" << cmd << "'.";
        addLog("CMDR   ", o.str().c_str(), 1);
        return true;
    }

    return false;
}

// ── Update logic ──────────────────────────────────────────────────────────────
static void emitInstallStyleLog() {
    static const char* srcs[] = {
        "APTCORE","DPKG   ","NETBUS ","FSYNC  ","NAVPKG ","SENSOR ",
        "PWRPKG ","SHIELD ","TRIGGR ","SYSDEP "};
    static const char* msgs[] = {
        "Reading package lists...",
        "Building dependency tree...",
        "Reading state information...",
        "Selecting previously unselected package nav-grid-cache",
        "Unpacking nav-grid-cache from sector-index.tar",
        "Preparing to configure quantum-routing-table",
        "Setting up long-range-sensor-firmware",
        "Processing triggers for shield-harmonics",
        "Scanning relay manifests for obsolete entries",
        "Fetched 12.7 MB in 3s from relay-47",
        "Installing new version of plasma-injector-map",
        "Configuring grav-plating calibration hooks",
        "Writing extended state information...",
        "Syncing star chart cache to local datastore",
        "Verifying checksums for reactor telemetry pack",
        "Resolving dependency: tachyon-lib >= 4.8.2",
        "Generating nav computer initramfs equivalent",
        "Updating comms array certificate bundle",
        "Cleaning temporary sector manifests",
        "Done",
    };
    static const char* warns[] = {
        "debconf: delaying package configuration, resolver busy",
        "W: transient checksum mismatch, retrying mirror",
        "W: relay-13 slow response, keeping current socket open",
        "dpkg: warning: old shield trigger left unprocessed",
    };

    int lines = 1;
    if (g_logBurstRemaining > 0 && randI(0, 99) < 38) {
        lines = randI(2, 5);
    } else if (randI(0, 99) < 10) {
        lines = randI(3, 7);
    }

    for (int n = 0; n < lines; n++) {
        if (randI(0, 99) < 9) {
            int i = randI(0, 3);
            addLog("WARN   ", warns[i], 1);
            continue;
        }

        int i = randI(0, 19);
        int s = randI(0, 9);
        if (randI(0, 99) < 24) {
            std::ostringstream o;
            o << msgs[i] << " [" << randI(1, 99) << "%]";
            addLog(srcs[s], o.str().c_str());
        } else {
            addLog(srcs[s], msgs[i]);
        }
    }
}

static int nextLogDelay() {
    if (g_logBurstRemaining > 0) {
        g_logBurstRemaining--;
        if (randI(0, 99) < 18) return randI(8, 18);
        return randI(1, 4);
    }

    int roll = randI(0, 99);
    if (roll < 20) {
        g_logBurstRemaining = randI(8, 24);
        return randI(1, 3);
    }
    if (roll < 45) return randI(3, 9);
    if (roll < 72) return randI(12, 28);
    if (roll < 92) return randI(42, 95);
    return randI(130, 260);
}

static int nextIncidentDelay() {
    return randI(180, 360);
}

static void resolveIncident() {
    if (g_incident.type == INC_NONE) return;

    std::ostringstream o;
    o << g_incident.label << " contained. Systems stabilizing.";
    addLog(g_incident.source, o.str().c_str());

    g_incident = {};
    g_nextIncidentTick = g_tick + nextIncidentDelay();
}

static void triggerIncident() {
    if (g_incident.type != INC_NONE) return;

    switch (randI(0, 3)) {
    case 0:
        g_incident = {INC_SOLAR_FLARE, randI(45, 75), g_tick + 8, "Solar flare front", "SHLDMGR", 1};
        nudgeSystem("SHIELD MATRIX", -18.f);
        nudgeSystem("COMMS ARRAY", -10.f);
        g_hd.tachyonFlux += 42.f;
        activateDamage("shields", 2, randI(2, 4), "SHLDMGR", "Port shield emitter failure reported during flare front.");
        addAlertLog("SHLDMGR", "Solar flare front detected. Shield harmonics destabilizing.", 1);
        addLog("COMMSYS", "Long-range comms degraded by ionized particle noise.");
        break;
    case 1:
        g_incident = {INC_COOLANT_LEAK, randI(40, 65), g_tick + 7, "Coolant leak", "REACTOR", 2};
        nudgeSystem("POWER CORE", -12.f);
        nudgeSystem("REACTOR TEMP", 260.f);
        g_hd.coreTemp += 380.f;
        activateDamage("reactor", 3, randI(3, 5), "REACTOR", "Reactor coolant loop B has gone offline.");
        g_crew.injuries += randI(1, 2);
        addAlertLog("REACTOR", "Critical coolant leak in primary loop. Reactor temperature rising.", 2);
        break;
    case 2:
        g_incident = {INC_HULL_BREACH, randI(35, 55), g_tick + 6, "Hull microfracture", "HULLSYS", 2};
        nudgeSystem("HULL INTEGRITY", -14.f);
        nudgeSystem("LIFE SUPPORT", -9.f);
        g_ls.pressureKPa -= 1.4f;
        g_ls.o2Pct -= 0.6f;
        activateDamage("deckc", 3, randI(3, 5), "HULLSYS", "Deck C breach confirmed. Damage control teams requested.");
        g_crew.injuries += randI(1, 3);
        if (randI(0, 99) < 25) g_crew.casualties += 1;
        addAlertLog("HULLSYS", "Hull microfracture on deck C. Cabin pressure dropping.", 2);
        break;
    default:
        g_incident = {INC_SENSOR_GHOST, randI(50, 80), g_tick + 9, "Sensor ghost", "NAVCORE", 1};
        nudgeSystem("NAV COMPUTER", -8.f);
        nudgeSystem("COMMS ARRAY", -6.f);
        g_glitch = std::max(g_glitch, 10);
        activateDamage("nav", 2, randI(2, 4), "NAVCORE", "Sensor lattice desync spreading across helm feeds.");
        addAlertLog("NAVCORE", "Phantom contact bloom detected. Sensor feed reliability compromised.", 1);
        break;
    }
}

static void updateIncident() {
    if (g_incident.type == INC_NONE) {
        if (g_tick >= g_nextIncidentTick && randI(0, 99) < 10) triggerIncident();
        return;
    }

    g_incident.ticksLeft--;

    switch (g_incident.type) {
    case INC_SOLAR_FLARE:
        nudgeSystem("SHIELD MATRIX", -randF(0.15f, 0.55f));
        nudgeSystem("COMMS ARRAY", -randF(0.08f, 0.28f));
        g_hd.tachyonFlux = std::clamp(g_hd.tachyonFlux + randF(1.5f, 5.5f), 720.f, 1050.f);
        g_glitch = std::max(g_glitch, 2);
        break;
    case INC_COOLANT_LEAK:
        nudgeSystem("POWER CORE", -randF(0.12f, 0.34f));
        nudgeSystem("REACTOR TEMP", randF(5.f, 14.f));
        g_hd.coreTemp = std::min(9500.f, g_hd.coreTemp + randF(18.f, 55.f));
        break;
    case INC_HULL_BREACH:
        nudgeSystem("HULL INTEGRITY", -randF(0.08f, 0.20f));
        nudgeSystem("LIFE SUPPORT", -randF(0.05f, 0.14f));
        g_ls.pressureKPa = std::max(98.f, g_ls.pressureKPa - randF(0.05f, 0.14f));
        g_ls.o2Pct = std::max(18.f, g_ls.o2Pct - randF(0.01f, 0.04f));
        break;
    case INC_SENSOR_GHOST:
        nudgeSystem("NAV COMPUTER", -randF(0.03f, 0.08f));
        nudgeSystem("COMMS ARRAY", -randF(0.04f, 0.12f));
        g_glitch = std::max(g_glitch, 4);
        break;
    default:
        break;
    }

    if (g_tick >= g_incident.nextPulseTick) {
        switch (g_incident.type) {
        case INC_SOLAR_FLARE:
            addLog("SHLDMGR", "Shield matrix compensating against flare surge.");
            break;
        case INC_COOLANT_LEAK:
            addAlertLog("REACTOR", "Coolant reserves falling. Thermal load increasing.", 1);
            break;
        case INC_HULL_BREACH:
            addAlertLog("LIFECTR", "Emergency pressure doors engaged around breach corridor.", 1);
            if (randI(0, 99) < 12) g_crew.injuries += 1;
            break;
        case INC_SENSOR_GHOST:
            addLog("NAVCORE", "False-positive contacts replicating across scan lattice.");
            break;
        default:
            break;
        }
        g_incident.nextPulseTick = g_tick + randI(14, 24);
    }

    if (g_incident.ticksLeft <= 0) resolveIncident();
}

static void updateContacts() {
    if (g_contacts.empty()) return;

    for (auto& c : g_contacts) {
        c.distanceLy = std::max(0.3f, c.distanceLy + randF(-0.12f, 0.08f) - c.velocityC * 0.05f);
        c.velocityC = std::clamp(c.velocityC + randF(-0.01f, 0.01f), 0.01f, 0.95f);
        c.weaponsLock = std::clamp(c.weaponsLock + randF(-2.f, 4.f), 0.f, 100.f);

        int baseThreat = (c.iff == IFF_HOSTILE ? 42 : c.iff == IFF_UNKNOWN ? 18 : 4);
        int distanceThreat = (int)std::max(0.f, 18.f - c.distanceLy * 2.1f);
        int lockThreat = (int)(c.weaponsLock / 5.f);
        c.threat = std::clamp(baseThreat + distanceThreat + lockThreat + randI(-2, 2), 0, 99);

        if (c.threat > 60 && c.iff == IFF_UNKNOWN && randI(0, 99) < 6)
            c.iff = IFF_HOSTILE;
        if (g_incident.type == INC_SENSOR_GHOST && randI(0, 99) < 8)
            c.iff = IFF_UNKNOWN;
    }

    if (randI(0, 999) < 6 && g_contacts.size() < 5) {
        Contact c;
        c.name = std::string("UNK-") + std::to_string(randI(100, 999));
        c.distanceLy = randF(4.2f, 14.5f);
        c.velocityC = randF(0.04f, 0.44f);
        c.weaponsLock = randF(0.f, 14.f);
        c.iff = randI(0, 99) < 25 ? IFF_FRIENDLY : IFF_UNKNOWN;
        c.threat = randI(10, 40);
        g_contacts.push_back(c);
        addLog("TACTIC ", "New contact acquired on long-range tracking lattice.");
    }
}

static void updatePowerRouting() {
    if (findSystem("SHIELD MATRIX"))
        nudgeSystem("SHIELD MATRIX", (g_power.shields - 25) * 0.010f);
    if (findSystem("ENGINE THRUST"))
        nudgeSystem("ENGINE THRUST", (g_power.engines - 25) * 0.010f);
    if (findSystem("LIFE SUPPORT"))
        nudgeSystem("LIFE SUPPORT", (g_power.lifeSupport - 25) * 0.008f);
    if (findSystem("POWER CORE"))
        nudgeSystem("POWER CORE", -std::abs(g_power.shields - 25) * 0.008f
                                -std::abs(g_power.engines - 25) * 0.007f
                                -std::abs(g_power.weapons - 25) * 0.006f);

    g_hd.fieldStrength = std::clamp(g_hd.fieldStrength + (g_power.engines - 25) * 0.02f, 0.f, 100.f);
    g_hd.coreTemp = std::clamp(g_hd.coreTemp + std::max(0, g_power.weapons - 25) * 2.5f
                                            + std::max(0, g_power.shields - 25) * 1.4f,
                               4200.f, 9500.f);
    g_ls.pressureKPa = std::clamp(g_ls.pressureKPa + (g_power.lifeSupport - 25) * 0.002f, 98.f, 105.f);
}

static void updateDamageControl() {
    for (auto& zone : g_damage) {
        if (!zone.active) continue;

        if (zone.code == "deckc") {
            nudgeSystem("HULL INTEGRITY", -0.05f * zone.severity);
            nudgeSystem("LIFE SUPPORT", -0.03f * zone.severity);
            g_ls.pressureKPa = std::max(98.f, g_ls.pressureKPa - 0.01f * zone.severity);
        } else if (zone.code == "shields") {
            nudgeSystem("SHIELD MATRIX", -0.06f * zone.severity);
        } else if (zone.code == "reactor") {
            nudgeSystem("POWER CORE", -0.04f * zone.severity);
            nudgeSystem("REACTOR TEMP", 1.6f * zone.severity);
            g_hd.coreTemp = std::min(9500.f, g_hd.coreTemp + 6.f * zone.severity);
        } else if (zone.code == "nav") {
            nudgeSystem("NAV COMPUTER", -0.05f * zone.severity);
            g_glitch = std::max(g_glitch, zone.severity);
        }
    }
}

static void updateCrewStatus() {
    int active = activeDamageCount();
    g_crew.medbayLoad = std::clamp(8 + g_crew.injuries * 6 + g_crew.casualties * 3 + active * 7, 0, 100);
    g_crew.efficiency = std::clamp(100.f - g_crew.injuries * 2.5f - g_crew.casualties * 8.f - active * 4.f, 42.f, 100.f);
}

static void updateRepairTeams() {
    for (auto& team : g_repairTeams) {
        if (!team.active) continue;
        int step = std::max(1, (int)std::round(g_crew.efficiency / 35.f));
        team.etaTicks = std::max(0, team.etaTicks - step);
        if (team.etaTicks == 0) {
            if (DamageZone* zone = findDamage(team.targetCode)) {
                zone->severity = std::max(0, zone->severity - 1);
                zone->repairNeed = std::max(0, zone->repairNeed - 1);
                std::ostringstream o;
                o << team.name << " completed a repair pass on " << zone->label << ".";
                addLog("ENGCTRL", o.str().c_str(), zone->severity > 0 ? 1 : 0);
                if (zone->severity == 0 || zone->repairNeed == 0) {
                    zone->active = false;
                    zone->severity = 0;
                    zone->repairNeed = 0;
                    addLog("ENGCTRL", (zone->label + " restored to operational tolerance.").c_str());
                }
            }
            team.active = false;
            team.targetCode.clear();
            team.priority = 0;
        }
    }

    for (auto& team : g_repairTeams) {
        if (team.active || g_repairQueue.empty()) continue;
        RepairOrder order = g_repairQueue.front();
        g_repairQueue.pop_front();
        DamageZone* zone = findDamage(order.targetCode);
        if (!zone || !zone->active) continue;

        team.active = true;
        team.targetCode = order.targetCode;
        team.priority = order.priority;
        team.etaTicks = std::max(16, 34 + zone->severity * 10 - (int)std::round(g_crew.efficiency / 6.f));
        std::ostringstream o;
        o << team.name << " dispatched to " << zone->label << " (ETA "
          << std::fixed << std::setprecision(1) << team.etaTicks / 10.f << "s).";
        addLog("ENGCTRL", o.str().c_str(), order.priority == 1 ? 1 : 0);
    }
}

static void updateSystems() {
    g_tick++;
    for (auto& s : g_sys) {
        s.value += randF(-s.jitter, s.jitter);
        s.value  = std::clamp(s.value, s.minV, s.maxV);
        if (strcmp(s.unit, "%") == 0) {
            s.sev = (s.value < 25) ? 2 : (s.value < 55) ? 1 : 0;
        }
    }
    // Power core is always warn below 65
    for (auto& s : g_sys)
        if (strcmp(s.name, "POWER CORE") == 0 && s.value < 65.f) s.sev = 1;

    updateIncident();
    updateContacts();
    updatePowerRouting();
    updateDamageControl();
    updateCrewStatus();
    updateRepairTeams();

    if (g_tick >= g_nextLogTick) {
        emitInstallStyleLog();
        g_nextLogTick = g_tick + nextLogDelay();
    }

    // Glitch management
    if (g_glitch > 0) g_glitch--;
    else if (randI(0, 280) == 0) g_glitch = randI(2, 9);
}

static void updateHyperdrive() {
    g_hd.quantumCohesion += randF(-0.25f, 0.25f);
    g_hd.quantumCohesion  = std::clamp(g_hd.quantumCohesion, 72.f, 97.f);
    g_hd.tachyonFlux     += randF(-4.f, 4.f);
    g_hd.tachyonFlux      = std::clamp(g_hd.tachyonFlux, 720.f, 1050.f);

    if (g_hd.engaged) {
        g_hd.fieldStrength += randF(0.4f, 1.8f);
        g_hd.coreTemp      += randF(30.f, 150.f);
        g_hd.readiness     += randF(0.2f, 1.2f);
        g_hd.fieldStrength  = std::min(g_hd.fieldStrength, 100.f);
        g_hd.coreTemp       = std::min(g_hd.coreTemp, 9500.f);
        g_hd.readiness      = std::min(g_hd.readiness, 100.f);

        if      (g_hd.coreTemp    > 8000.f)  g_hd.status = "OVERHEAT!";
        else if (g_hd.readiness  >= 100.f)   g_hd.status = "JUMP READY";
        else if (g_hd.readiness  >=  70.f)   g_hd.status = "PRIMING";
        else if (g_hd.readiness  >=  30.f)   g_hd.status = "SPOOLING";
        else                                  g_hd.status = "CHARGING";

        if (g_hd.coreTemp > 8000.f && strcmp(g_hd.status,"OVERHEAT!") == 0) {
            static int lastWarn = -999;
            if (g_tick - lastWarn > 30) {
                addAlertLog("HYPDRV ", "CRITICAL: Core temperature exceeding limits!", 2);
                lastWarn = g_tick;
            }
        }
    } else {
        g_hd.fieldStrength = std::max(0.f, g_hd.fieldStrength - 1.2f);
        g_hd.coreTemp      = std::max(4200.f, g_hd.coreTemp - 80.f);
        if (g_hd.fieldStrength <= 0.f) {
            g_hd.readiness = 0.f;
            g_hd.status    = "STANDBY";
        }
    }

    if (std::strcmp(g_hd.status, "JUMP READY") == 0) {
        if (!g_jumpReadyTonePlayed) {
            addLog("HYPDRV ", "Hyperdrive is fully primed and awaiting command.");
            queueBeeps(1);
            g_jumpReadyTonePlayed = true;
        }
    } else {
        g_jumpReadyTonePlayed = false;
    }
}

static void updateLifeSupport() {
    g_ls.o2Pct       += randF(-0.04f, 0.04f);
    g_ls.o2Pct        = std::clamp(g_ls.o2Pct, 18.f, 24.f);
    g_ls.co2Ppm      += randF(-6.f, 6.f);
    g_ls.co2Ppm       = std::clamp(g_ls.co2Ppm, 350.f, 900.f);
    g_ls.pressureKPa += randF(-0.12f, 0.12f);
    g_ls.pressureKPa  = std::clamp(g_ls.pressureKPa, 98.f, 105.f);
    g_ls.tempC       += randF(-0.06f, 0.06f);
    g_ls.tempC        = std::clamp(g_ls.tempC, 19.f, 24.f);
    g_ls.humidity    += randF(-0.2f, 0.2f);
    g_ls.humidity     = std::clamp(g_ls.humidity, 35.f, 65.f);
    g_ls.radUsvhr    += randF(-0.04f, 0.04f);
    g_ls.radUsvhr     = std::clamp(g_ls.radUsvhr, 0.5f, 8.f);

    bool warn = g_ls.o2Pct < 19.5f || g_ls.o2Pct > 23.5f ||
                g_ls.co2Ppm > 800.f ||
                g_ls.pressureKPa < 99.f || g_ls.pressureKPa > 104.f ||
                g_ls.tempC < 20.f || g_ls.tempC > 23.f ||
                g_ls.radUsvhr > 6.f;
    g_ls.status = warn ? "WARNING" : "NOMINAL";
}

static void pumpAudio(long long nowMs) {
    if (g_audioMuted) {
        g_pendingBeeps = 0;
        return;
    }
    if (g_pendingBeeps <= 0 || nowMs < g_nextBeepAtMs) return;
    beep();
    g_pendingBeeps--;
    g_nextBeepAtMs = nowMs + 70;
}

static void pumpFlash() {
    if (g_flashTicks <= 0) return;
    flash();
    g_flashTicks--;
}

static std::string trimCopy(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace((unsigned char)s[start])) start++;
    size_t end = s.size();
    while (end > start && std::isspace((unsigned char)s[end - 1])) end--;
    return s.substr(start, end - start);
}

static std::string normalizeCommand(const std::string& s) {
    std::string cmd = trimCopy(s);
    if (!cmd.empty() && cmd[0] == '/') cmd.erase(0, 1);
    return trimCopy(cmd);
}

static void wrapText(const std::string& text, int width, std::vector<std::string>& out) {
    out.clear();
    std::istringstream in(text);
    std::string word;
    std::string line;

    while (in >> word) {
        if ((int)word.size() > width) {
            if (!line.empty()) {
                out.push_back(line);
                line.clear();
            }
            for (size_t i = 0; i < word.size(); i += (size_t)width)
                out.push_back(word.substr(i, (size_t)width));
            continue;
        }

        if (line.empty()) line = word;
        else if ((int)(line.size() + 1 + word.size()) <= width) line += " " + word;
        else {
            out.push_back(line);
            line = word;
        }
    }

    if (!line.empty()) out.push_back(line);
    if (out.empty()) out.push_back("");
}

// ── Drawing helpers ───────────────────────────────────────────────────────────
static void drawBar(WINDOW* w, int y, int x, int width,
                    float pct, int clr, int attr = 0) {
    pct = std::clamp(pct, 0.f, 100.f);
    int filled = (int)(pct / 100.f * (float)width);
    wattron(w, COLOR_PAIR(clr) | attr);
    mvwaddch(w, y, x, '[');
    for (int i = 0; i < width; i++)
        waddch(w, i < filled ? '#' : (i % 4 == 0 ? ':' : '.'));
    waddch(w, ']');
    wattroff(w, COLOR_PAIR(clr) | attr);
}

static void grimyBorder(WINDOW* w, const char* title, int clr) {
    int rows, cols;
    getmaxyx(w, rows, cols);
    wattron(w, COLOR_PAIR(clr));
    // corners
    mvwaddch(w, 0,      0,        '+');
    mvwaddch(w, 0,      cols - 1, '+');
    mvwaddch(w, rows-1, 0,        '+');
    mvwaddch(w, rows-1, cols - 1, '+');
    // top / bottom
    for (int i = 1; i < cols - 1; i++) {
        mvwaddch(w, 0,      i, '-');
        mvwaddch(w, rows-1, i, '-');
    }
    // sides
    for (int i = 1; i < rows - 1; i++) {
        mvwaddch(w, i, 0,        '|');
        mvwaddch(w, i, cols - 1, '|');
    }
    wattroff(w, COLOR_PAIR(clr));

    if (title && *title) {
        int tx = (cols - (int)strlen(title) - 4) / 2;
        if (tx < 1) tx = 1;
        wattron(w, COLOR_PAIR(clr) | A_BOLD);
        mvwprintw(w, 0, tx, "[ %s ]", title);
        wattroff(w, COLOR_PAIR(clr) | A_BOLD);
    }
}

static void hline_dim(WINDOW* w, int y, int x1, int x2) {
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    for (int i = x1; i <= x2; i++) mvwaddch(w, y, i, '-');
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
}

struct Layout {
    int rows = 0;
    int cols = 0;
    int headerH = 0;
    int bodyY = 0;
    int bodyH = 0;
    int sysW = 0;
    int logW = 0;
    int hdW = 0;
    int hdH = 0;
    int tacH = 0;
    int lsH = 0;
    bool usable = false;
};

static Layout makeLayout(int rows, int cols) {
    Layout l;
    l.rows = rows;
    l.cols = cols;
    l.usable = rows >= 18 && cols >= 60;
    if (!l.usable) return l;

    l.headerH = (rows >= 22) ? 4 : 3;
    l.bodyY = l.headerH;
    l.bodyH = rows - l.headerH;

    l.sysW = std::max(22, cols * 30 / 100);
    l.logW = std::max(24, cols * 38 / 100);
    l.hdW  = cols - l.sysW - l.logW;

    if (l.hdW < 14) {
        l.hdW  = 14;
        l.logW = cols - l.sysW - l.hdW;
    }
    if (l.logW < 24) {
        l.logW = 24;
        l.sysW = cols - l.logW - l.hdW;
    }
    if (l.sysW < 22) {
        l.sysW = 22;
        l.logW = cols - l.sysW - l.hdW;
    }

    if (l.sysW < 22 || l.logW < 24 || l.hdW < 14 || l.bodyH < 10) {
        l.usable = false;
        return l;
    }

    l.hdH = std::max(8, l.bodyH * 9 / 20);
    l.tacH = std::max(6, l.bodyH / 4);
    l.lsH = l.bodyH - l.hdH - l.tacH;

    if (l.lsH < 6) {
        l.lsH = 6;
        l.tacH = std::max(6, l.bodyH - l.hdH - l.lsH);
    }
    if (l.tacH < 6) {
        l.tacH = 6;
        l.hdH = l.bodyH - l.tacH - l.lsH;
    }

    if (l.hdH < 8 || l.tacH < 6 || l.lsH < 6) l.usable = false;
    return l;
}

static void drawResizePrompt(int rows, int cols) {
    erase();
    wbkgd(stdscr, COLOR_PAIR(C_NORMAL));

    const char* title = "NEBULA-7 CONTROL BRIDGE";
    const char* line1 = "Terminal is too small for the dashboard.";
    const char* line2 = "Resize to at least 60x18 or press Q to quit.";
    char line3[64];
    std::snprintf(line3, sizeof(line3), "Current size: %dx%d", cols, rows);

    int y = std::max(1, rows / 2 - 2);
    int x0 = std::max(0, (cols - (int)std::strlen(title)) / 2);
    int x1 = std::max(0, (cols - (int)std::strlen(line1)) / 2);
    int x2 = std::max(0, (cols - (int)std::strlen(line2)) / 2);
    int x3 = std::max(0, (cols - (int)std::strlen(line3)) / 2);

    attron(COLOR_PAIR(C_BRIGHT) | A_BOLD);
    mvprintw(y, x0, "%s", title);
    attroff(COLOR_PAIR(C_BRIGHT) | A_BOLD);

    attron(COLOR_PAIR(C_WARN));
    mvprintw(y + 1, x1, "%s", line1);
    mvprintw(y + 2, x2, "%s", line2);
    attroff(COLOR_PAIR(C_WARN));

    attron(COLOR_PAIR(C_DIM) | A_DIM);
    mvprintw(y + 3, x3, "%s", line3);
    attroff(COLOR_PAIR(C_DIM) | A_DIM);

    refresh();
}

// ── Panel draw functions ──────────────────────────────────────────────────────
static void drawHeader(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);

    grimyBorder(w, nullptr, C_NORMAL);

    // decorative scanline top row
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    for (int i = 1; i < cols - 1; i += 6)
        mvwprintw(w, 1, i, ":-:");
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);

    // Ship title
    static const char* SHIP = ">>>  N E B U L A - 7   C O N T R O L   B R I D G E  <<<";
    int sx = std::max(1, (cols - (int)strlen(SHIP)) / 2);
    wattron(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);
    mvwprintw(w, 1, sx, "%s", SHIP);
    wattroff(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);

    // Status line
    std::string sl = "SECTOR: ALPHA-9  |  COORDS: 4471.3 x 2847.1 x 0891.0  |  STARDATE: " + stardate();
    int slx = std::max(1, (cols - (int)sl.size()) / 2);
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(w, 2, slx, "%s", sl.c_str());
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);

    if (g_incident.type != INC_NONE && rows >= 4) {
        int iclr = (g_incident.severity >= 2) ? C_CRIT : C_WARN;
        wattron(w, COLOR_PAIR(iclr) | A_BOLD | (g_incident.severity >= 2 ? A_BLINK : 0));
        mvwprintw(w, rows - 2, 2, "INCIDENT: %s", g_incident.label);
        wattroff(w, COLOR_PAIR(iclr) | A_BOLD | (g_incident.severity >= 2 ? A_BLINK : 0));
    }

    // Right side status badge
    wattron(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);
    mvwprintw(w, 1, cols - 10, "[ONLINE]");
    wattroff(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);

    if (cols >= 24) {
        int aclr = g_audioMuted ? C_WARN : C_ACCENT;
        wattron(w, COLOR_PAIR(aclr) | A_BOLD);
        mvwprintw(w, rows - 2, cols - 20, "ALARM:%s", g_audioMuted ? " MUTED" : " SOUND");
        wattroff(w, COLOR_PAIR(aclr) | A_BOLD);
    }

    // Glitch artifact
    if (g_glitch > 0) {
        int gx = randI(1, cols - 8);
        int gy = randI(1, rows - 2);
        wattron(w, COLOR_PAIR(C_DIM));
        mvwprintw(w, gy, gx, "%%$#@!");
        wattroff(w, COLOR_PAIR(C_DIM));
    }

    wnoutrefresh(w);
}

static void drawSystems(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);

    grimyBorder(w, "SHIP SYSTEMS", C_NORMAL);

    int y = 1;
    int barW = cols - 4;

    for (auto& s : g_sys) {
        if (y >= rows - 2) break;

        int clr = (s.sev == 2) ? C_CRIT : (s.sev == 1) ? C_WARN : C_BRIGHT;

        // Alert blink on left
        if (s.sev == 2) {
            wattron(w, COLOR_PAIR(C_CRIT) | A_BLINK | A_BOLD);
            mvwprintw(w, y, 1, "!!");
            wattroff(w, COLOR_PAIR(C_CRIT) | A_BLINK | A_BOLD);
        } else if (s.sev == 1) {
            wattron(w, COLOR_PAIR(C_WARN));
            mvwprintw(w, y, 1, ">>");
            wattroff(w, COLOR_PAIR(C_WARN));
        } else {
            wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
            mvwprintw(w, y, 1, "::");
            wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        }

        // Name
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 4, "%-13s", s.name);
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);

        // Value right-aligned
        char vbuf[16];
        if      (strcmp(s.unit, "%") == 0) std::snprintf(vbuf, sizeof(vbuf), "%5.1f%%", s.value);
        else if (strcmp(s.unit, "K") == 0) std::snprintf(vbuf, sizeof(vbuf), "%4.0fK",  s.value);
        else                               std::snprintf(vbuf, sizeof(vbuf), "%5.2fG",  s.value);

        int vx = cols - 1 - (int)strlen(vbuf);
        wattron(w, COLOR_PAIR(clr) | A_BOLD);
        mvwprintw(w, y, vx, "%s", vbuf);
        wattroff(w, COLOR_PAIR(clr) | A_BOLD);
        y++;

        // Bar
        float pct = 0.f;
        if      (strcmp(s.unit, "%") == 0) pct = s.value;
        else if (strcmp(s.unit, "K") == 0) pct = (s.value - s.minV) / (s.maxV - s.minV) * 100.f;
        else                               pct = (s.value / 1.2f) * 100.f;
        drawBar(w, y, 2, barW, pct, clr);
        y++;

        if (y < rows - 2) {
            hline_dim(w, y, 2, cols - 2);
            y++;
        }
    }

    wnoutrefresh(w);
}

static void drawLog(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);

    grimyBorder(w, "SHIP LOG", C_NORMAL);

    // Live badge
    wattron(w, COLOR_PAIR(C_BRIGHT) | A_BOLD | A_BLINK);
    mvwprintw(w, 0, cols - 9, "[LIVE]");
    wattroff(w, COLOR_PAIR(C_BRIGHT) | A_BOLD | A_BLINK);

    // Column headers
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM | A_BOLD);
    mvwprintw(w, 1, 1, "%-12s %-8s %s", "TIMESTAMP", "SOURCE", "MESSAGE");
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM | A_BOLD);
    hline_dim(w, 2, 1, cols - 2);

    // Log entries, newest at bottom
    int startY = rows - 3;  // leave room for prompt + border
    for (size_t i = 0; i < g_log.size(); i++) {
        int y = startY - (int)i;
        if (y < 3) break;

        const auto& e = g_log[i];
        int clr = (e.sev == 2) ? C_CRIT : (e.sev == 1) ? C_WARN : C_NORMAL;

        // Severity prefix
        if (e.sev == 2) {
            wattron(w, COLOR_PAIR(C_CRIT) | A_BLINK);
            mvwaddch(w, y, 1, '!');
            wattroff(w, COLOR_PAIR(C_CRIT) | A_BLINK);
        } else if (e.sev == 1) {
            wattron(w, COLOR_PAIR(C_WARN));
            mvwaddch(w, y, 1, '>');
            wattroff(w, COLOR_PAIR(C_WARN));
        } else {
            wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
            mvwaddch(w, y, 1, ' ');
            wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        }

        // Timestamp
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-12s", e.ts.c_str());
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);

        // Source
        wattron(w, COLOR_PAIR(C_ACCENT));
        mvwprintw(w, y, 15, "[%-7s]", e.src.c_str());
        wattroff(w, COLOR_PAIR(C_ACCENT));

        // Message
        int msgX  = 25;
        int msgW  = cols - msgX - 1;
        std::string msg = e.msg;
        if ((int)msg.size() > msgW) msg = msg.substr(0, msgW - 1);
        wattron(w, COLOR_PAIR(clr));
        mvwprintw(w, y, msgX, "%s", msg.c_str());
        wattroff(w, COLOR_PAIR(clr));
    }

    // Prompt / input line
    wattron(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);
    mvwprintw(w, rows - 2, 1, "> ");
    wattroff(w, COLOR_PAIR(C_BRIGHT) | A_BOLD);
    if (g_inputMode != INPUT_NONE) {
        // Show typed text, clipped to available width
        int maxIn = cols - 5;
        std::string disp = g_inputBuf;
        if ((int)disp.size() > maxIn) disp = disp.substr(disp.size() - maxIn);
        wattron(w, COLOR_PAIR(C_ACCENT));
        mvwprintw(w, rows - 2, 3, "%s", disp.c_str());
        wattroff(w, COLOR_PAIR(C_ACCENT));
        wattron(w, COLOR_PAIR(C_ACCENT) | A_BLINK);
        mvwaddch(w, rows - 2, 3 + (int)disp.size(), '_');
        wattroff(w, COLOR_PAIR(C_ACCENT) | A_BLINK);
        // mode label at far right
        wattron(w, COLOR_PAIR(C_WARN) | A_BOLD);
        mvwprintw(w, rows - 2, cols - 17,
                  "%s", g_inputMode == INPUT_PA_ANNOUNCE ? "[PA MESSAGE]" : "[TYPING]");
        wattroff(w, COLOR_PAIR(C_WARN) | A_BOLD);
    } else {
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, rows - 2, 3, "[T] type, use / for functions");
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        wattron(w, COLOR_PAIR(C_NORMAL) | A_BLINK);
        mvwaddch(w, rows - 2, 2, '_');
        wattroff(w, COLOR_PAIR(C_NORMAL) | A_BLINK);
    }

    // Glitch noise
    if (g_glitch > 0 && randI(0, 3) == 0) {
        static const char* noise[] = {"%%", "##", "$$", "@@"};
        int gy = randI(3, rows - 4);
        int gx = randI(cols / 2, cols - 4);
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, gy, gx, "%s", noise[randI(0, 3)]);
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
    }

    wnoutrefresh(w);
}

static void drawPaDialog(int rows, int cols) {
    if (!g_paDialogVisible) return;

    int boxW = std::min(cols - 8, 68);
    int boxH = std::min(rows - 6, 12);
    if (boxW < 30 || boxH < 7) return;

    int startY = (rows - boxH) / 2;
    int startX = (cols - boxW) / 2;
    WINDOW* dialog = newwin(boxH, boxW, startY, startX);
    if (!dialog) return;

    wbkgd(dialog, COLOR_PAIR(C_NORMAL));
    werase(dialog);
    grimyBorder(dialog, "PUBLIC ANNOUNCEMENT", C_ACCENT);

    wattron(dialog, COLOR_PAIR(C_WARN) | A_BOLD);
    mvwprintw(dialog, 1, 2, "Broadcasting to shipwide comms");
    wattroff(dialog, COLOR_PAIR(C_WARN) | A_BOLD);

    std::vector<std::string> lines;
    wrapText(g_paMessage, boxW - 6, lines);
    int maxLines = boxH - 5;
    for (int i = 0; i < maxLines && i < (int)lines.size(); i++) {
        wattron(dialog, COLOR_PAIR(C_BRIGHT));
        mvwprintw(dialog, 3 + i, 3, "%s", lines[i].c_str());
        wattroff(dialog, COLOR_PAIR(C_BRIGHT));
    }

    wattron(dialog, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(dialog, boxH - 2, 2, "Press any key to close");
    wattroff(dialog, COLOR_PAIR(C_DIM) | A_DIM);

    wnoutrefresh(dialog);
    delwin(dialog);
}

static void drawCommandPalette(int rows, int cols) {
    if (g_inputMode != INPUT_LOG || g_inputBuf.empty() || g_inputBuf[0] != '/') return;

    std::string query = normalizeCommand(g_inputBuf);
    std::vector<const CommandInfo*> matches;
    for (const auto& cmd : g_commands) {
        if (query.empty() || std::string(cmd.name).find(query) == 0)
            matches.push_back(&cmd);
    }

    int visible = std::min(4, (int)matches.size());
    int boxW = std::min(cols - 8, 58);
    int boxH = std::max(6, visible + 4);
    if (boxW < 30 || boxH >= rows) return;

    int startY = rows - boxH - 2;
    if (startY < 1) startY = 1;
    int startX = 3;

    WINDOW* menu = newwin(boxH, boxW, startY, startX);
    if (!menu) return;

    wbkgd(menu, COLOR_PAIR(C_NORMAL));
    werase(menu);
    grimyBorder(menu, "FUNCTIONS", C_ACCENT);

    wattron(menu, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(menu, 1, 2, "Type a function and press Enter");
    wattroff(menu, COLOR_PAIR(C_DIM) | A_DIM);

    if (matches.empty()) {
        wattron(menu, COLOR_PAIR(C_WARN) | A_BOLD);
        mvwprintw(menu, 3, 2, "No matching functions");
        wattroff(menu, COLOR_PAIR(C_WARN) | A_BOLD);
    } else {
        for (int i = 0; i < visible; i++) {
            wattron(menu, COLOR_PAIR(C_BRIGHT) | A_BOLD);
            mvwprintw(menu, 3 + i, 2, "/%s", matches[i]->name);
            wattroff(menu, COLOR_PAIR(C_BRIGHT) | A_BOLD);

            wattron(menu, COLOR_PAIR(C_DIM) | A_DIM);
            mvwprintw(menu, 3 + i, 10, "%s", matches[i]->description);
            wattroff(menu, COLOR_PAIR(C_DIM) | A_DIM);
        }
    }

    wnoutrefresh(menu);
    delwin(menu);
}

static void drawHyperdrive(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);
    int innerW = cols - 2;

    grimyBorder(w, "HYPERDRIVE", C_NORMAL);

    int y = 1;

    // Status banner
    bool overheat  = strcmp(g_hd.status, "OVERHEAT!") == 0;
    bool jumpReady = strcmp(g_hd.status, "JUMP READY") == 0;
    int scl = overheat ? C_CRIT : jumpReady ? C_BRIGHT : g_hd.engaged ? C_WARN : C_NORMAL;
    int sat = (g_hd.engaged || overheat) ? (A_BOLD | A_BLINK) : A_BOLD;

    wattron(w, COLOR_PAIR(scl) | sat);
    mvwprintw(w, y, 2, "STATUS: %-12s", g_hd.status);
    wattroff(w, COLOR_PAIR(scl) | sat);

    // Engaged indicator on right
    if (g_hd.engaged) {
        wattron(w, COLOR_PAIR(C_WARN) | A_BLINK | A_BOLD);
        mvwprintw(w, y, cols - 9, "[ACTIVE]");
        wattroff(w, COLOR_PAIR(C_WARN) | A_BLINK | A_BOLD);
    }
    y++;

    hline_dim(w, y++, 1, cols - 2);

    // Helper lambda: one metric row + mini-bar
    auto metric = [&](const char* lbl, const char* val, float pct, int clr) {
        if (y >= rows - 3) return;
        // label left
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-17s", lbl);
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        // value right
        int vx = cols - 1 - (int)strlen(val);
        wattron(w, COLOR_PAIR(clr) | A_BOLD);
        mvwprintw(w, y, vx, "%s", val);
        wattroff(w, COLOR_PAIR(clr) | A_BOLD);
        y++;
        // bar
        drawBar(w, y++, 2, innerW - 2, pct, clr);
    };

    char buf[24];

    // Field strength
    int fclr = g_hd.fieldStrength > 60 ? C_BRIGHT : C_WARN;
    std::snprintf(buf, sizeof(buf), "%5.1f%%", g_hd.fieldStrength);
    metric("FIELD STRENGTH", buf, g_hd.fieldStrength, fclr);

    // Quantum cohesion
    std::snprintf(buf, sizeof(buf), "%5.1f%%", g_hd.quantumCohesion);
    metric("QUANTUM COHESION", buf, g_hd.quantumCohesion, C_BRIGHT);

    // Dark matter fuel
    int dmclr = g_hd.darkMatter < 30 ? C_CRIT : (g_hd.darkMatter < 50 ? C_WARN : C_BRIGHT);
    std::snprintf(buf, sizeof(buf), "%5.1f%%", g_hd.darkMatter);
    metric("DARK MATTER FUEL", buf, g_hd.darkMatter, dmclr);

    // Core temp
    int ctclr = g_hd.coreTemp > 7000 ? C_CRIT : (g_hd.coreTemp > 5500 ? C_WARN : C_NORMAL);
    std::snprintf(buf, sizeof(buf), "%5.0fK", g_hd.coreTemp);
    metric("CORE TEMP", buf, g_hd.coreTemp / 9500.f * 100.f, ctclr);

    // Jump range (no bar)
    if (y < rows - 4) {
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-17s", "JUMP RANGE");
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        std::snprintf(buf, sizeof(buf), "%4.1f LY", g_hd.jumpRange);
        wattron(w, COLOR_PAIR(C_ACCENT) | A_BOLD);
        mvwprintw(w, y, cols - 1 - (int)strlen(buf), "%s", buf);
        wattroff(w, COLOR_PAIR(C_ACCENT) | A_BOLD);
        y++;
    }
    // Tachyon flux (no bar)
    if (y < rows - 4) {
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-17s", "TACHYON FLUX");
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        std::snprintf(buf, sizeof(buf), "%.1f THz", g_hd.tachyonFlux);
        wattron(w, COLOR_PAIR(C_NORMAL));
        mvwprintw(w, y, cols - 1 - (int)strlen(buf), "%s", buf);
        wattroff(w, COLOR_PAIR(C_NORMAL));
        y++;
    }

    // Readiness section
    if (y < rows - 5) {
        hline_dim(w, y++, 1, cols - 2);

        int rdclr = g_hd.readiness >= 100 ? C_BRIGHT :
                    (g_hd.readiness >=  50 ? C_WARN   : C_CRIT);
        std::snprintf(buf, sizeof(buf), "%5.1f%%", g_hd.readiness);
        wattron(w, COLOR_PAIR(rdclr) | A_BOLD);
        mvwprintw(w, y, 2, "READINESS");
        mvwprintw(w, y, cols - 1 - (int)strlen(buf), "%s", buf);
        wattroff(w, COLOR_PAIR(rdclr) | A_BOLD);
        y++;

        // Big readiness bar
        if (y < rows - 3)
            drawBar(w, y++, 2, innerW - 2, g_hd.readiness, rdclr, A_BOLD);
    }

    // Controls hint at bottom
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(w, rows - 2, 2, "[H]ENGAGE [S]ABORT [M]MUTE [T]LOG [Q]QUIT");
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);

    wnoutrefresh(w);
}

static void drawTactical(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);

    grimyBorder(w, "TACTICAL / NAV", C_NORMAL);

    int y = 1;
    const Subsystem* shields = findSystem("SHIELD MATRIX");
    const Subsystem* power = findSystem("POWER CORE");
    const Subsystem* hull = findSystem("HULL INTEGRITY");
    const Subsystem* nav = findSystem("NAV COMPUTER");
    const Subsystem* thrust = findSystem("ENGINE THRUST");
    const Subsystem* reactor = findSystem("REACTOR TEMP");

    int warnCount = 0;
    int critCount = 0;
    for (const auto& s : g_sys) {
        if (s.sev == 2) critCount++;
        else if (s.sev == 1) warnCount++;
    }

    int aclr = critCount > 0 ? C_CRIT : (warnCount > 0 || g_incident.type != INC_NONE ? C_WARN : C_BRIGHT);
    const char* state = critCount > 0 ? "RED ALERT" :
                        (warnCount > 0 || g_incident.type != INC_NONE ? "YELLOW ALERT" : "CLEAR");
    wattron(w, COLOR_PAIR(aclr) | A_BOLD | (aclr == C_CRIT ? A_BLINK : 0));
    mvwprintw(w, y, 2, "ALERT:%-12s", state);
    wattroff(w, COLOR_PAIR(aclr) | A_BOLD | (aclr == C_CRIT ? A_BLINK : 0));

    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(w, y, cols - 18, "DMG:%d Q:%d", activeDamageCount(), (int)g_repairQueue.size());
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
    y++;

    auto section = [&](const char* label) {
        if (y >= rows - 2) return;
        hline_dim(w, y++, 1, cols - 2);
        if (y >= rows - 2) return;
        wattron(w, COLOR_PAIR(C_ACCENT) | A_BOLD);
        mvwprintw(w, y++, 2, "%s", label);
        wattroff(w, COLOR_PAIR(C_ACCENT) | A_BOLD);
    };

    auto row = [&](const char* label, const std::string& value, int clr) {
        if (y >= rows - 2) return;
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-11s", label);
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        std::string clipped = value.substr(0, (size_t)std::max(1, cols - 15));
        wattron(w, COLOR_PAIR(clr) | A_BOLD);
        mvwprintw(w, y, 14, "%s", clipped.c_str());
        wattroff(w, COLOR_PAIR(clr) | A_BOLD);
        y++;
    };

    section("POWER / HULL");
    if (shields) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%5.1f%%  route %d%%", shields->value, g_power.shields);
        row("Shields", buf, shields->sev == 2 ? C_CRIT : shields->sev == 1 ? C_WARN : C_BRIGHT);
    }
    if (power) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "%5.1f%%  weapons %d%%", power->value, g_power.weapons);
        row("Core Load", buf, power->sev == 2 ? C_CRIT : power->sev == 1 ? C_WARN : C_BRIGHT);
    }
    char warpBuf[48];
    std::snprintf(warpBuf, sizeof(warpBuf), "%5.1f%%  engines %d%%", g_hd.fieldStrength, g_power.engines);
    row("Warp Pwr", warpBuf, g_hd.engaged ? C_WARN : C_NORMAL);
    {
        char reactorBuf[48];
        std::snprintf(reactorBuf, sizeof(reactorBuf), "%5.0fK  life %d%%", g_hd.coreTemp, g_power.lifeSupport);
        int reactorClr = (reactor && reactor->value > 4200.f) || g_hd.coreTemp > 8000.f ? C_CRIT :
                         ((reactor && reactor->value > 3200.f) || g_hd.coreTemp > 6000.f) ? C_WARN : C_BRIGHT;
        row("Reactor", reactorBuf, reactorClr);
    }
    if (hull) {
        char hullBuf[48];
        std::snprintf(hullBuf, sizeof(hullBuf), "%5.1f%% hull integrity", hull->value);
        row("Integrity", hullBuf, hull->sev == 2 ? C_CRIT : hull->sev == 1 ? C_WARN : C_BRIGHT);
    }
    if (nav && thrust) {
        char navBuf[48];
        std::snprintf(navBuf, sizeof(navBuf), "nav %5.1f%% helm %5.1f%%", nav->value, thrust->value);
        row("Helm/Nav", navBuf, (nav->sev == 2 || thrust->sev == 2) ? C_CRIT : (nav->sev == 1 || thrust->sev == 1) ? C_WARN : C_BRIGHT);
    }

    section("THREAT TRACK");
    wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
    mvwprintw(w, y++, 2, "ID      DIST   VEL   THR LOCK  IFF");
    wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
    for (size_t i = 0; i < g_contacts.size() && i < 3 && y < rows - 2; i++) {
        const auto& c = g_contacts[i];
        int clr = c.iff == IFF_HOSTILE ? C_CRIT : c.iff == IFF_UNKNOWN ? C_WARN : C_BRIGHT;
        wattron(w, COLOR_PAIR(clr) | (c.iff == IFF_HOSTILE ? A_BOLD : 0));
        mvwprintw(w, y, 2, "%-7s %4.1fly %4.2fc %3d %4.0f%% %-7s",
                  c.name.c_str(), c.distanceLy, c.velocityC, c.threat, c.weaponsLock, iffLabel(c.iff));
        wattroff(w, COLOR_PAIR(clr) | (c.iff == IFF_HOSTILE ? A_BOLD : 0));
        y++;
    }

    section("DAMAGE / CREW");
    int shownDamage = 0;
    for (const auto& zone : g_damage) {
        if (!zone.active || y >= rows - 2 || shownDamage >= 2) continue;
        std::ostringstream o;
        o << zone.label << " S" << zone.severity << " R" << zone.repairNeed;
        row("Damage", o.str(), zone.severity >= 3 ? C_CRIT : C_WARN);
        shownDamage++;
    }
    if (shownDamage == 0) row("Damage", "no active localized failures", C_BRIGHT);

    {
        char crewBuf[48];
        std::snprintf(crewBuf, sizeof(crewBuf), "KIA %d INJ %d MED %d%%", g_crew.casualties, g_crew.injuries, g_crew.medbayLoad);
        row("Crew", crewBuf, g_crew.injuries > 4 || g_crew.casualties > 0 ? C_WARN : C_BRIGHT);
        char effBuf[48];
        std::snprintf(effBuf, sizeof(effBuf), "%4.0f%% repair efficiency", g_crew.efficiency);
        row("Efficiency", effBuf, g_crew.efficiency < 70.f ? C_WARN : C_BRIGHT);
    }

    section("REPAIR TEAMS");
    for (size_t i = 0; i < g_repairTeams.size() && y < rows - 2; i++) {
        const auto& team = g_repairTeams[i];
        if (team.active) {
            const DamageZone* zone = findDamage(team.targetCode);
            std::ostringstream o;
            o << team.name << " -> " << (zone ? zone->label : team.targetCode)
              << " ETA " << std::fixed << std::setprecision(1) << team.etaTicks / 10.f << "s P" << team.priority;
            row("Team", o.str(), team.priority == 1 ? C_WARN : C_BRIGHT);
        } else {
            row("Team", team.name + std::string(" idle"), C_DIM);
        }
    }

    if (!g_repairQueue.empty() && y < rows - 2) {
        const RepairOrder& order = g_repairQueue.front();
        const DamageZone* zone = findDamage(order.targetCode);
        row("Queue", (zone ? zone->label : order.targetCode) + std::string(" P") + std::to_string(order.priority), C_ACCENT);
    }

    wnoutrefresh(w);
}

static void drawLifeSupport(WINDOW* w) {
    werase(w);
    wbkgd(w, COLOR_PAIR(C_NORMAL));
    int rows, cols;
    getmaxyx(w, rows, cols);
    int innerW = cols - 2;

    grimyBorder(w, "LIFE SUPPORT", C_NORMAL);

    int y = 1;

    bool nominal = strcmp(g_ls.status, "NOMINAL") == 0;
    int  scl = nominal ? C_BRIGHT : C_WARN;
    int  sat = nominal ? A_BOLD : (A_BOLD | A_BLINK);
    wattron(w, COLOR_PAIR(scl) | sat);
    mvwprintw(w, y, 2, "STATUS: %-10s", g_ls.status);
    wattroff(w, COLOR_PAIR(scl) | sat);
    y++;

    hline_dim(w, y++, 1, cols - 2);

    bool withBars = (rows >= 18);

    auto lsRow = [&](const char* lbl, const char* val, float pct, int clr) {
        if (y >= rows - 1) return;
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "%-12s", lbl);
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        int vx = cols - 1 - (int)strlen(val);
        if (vx >= 14) {
            wattron(w, COLOR_PAIR(clr) | A_BOLD);
            mvwprintw(w, y, vx, "%s", val);
            wattroff(w, COLOR_PAIR(clr) | A_BOLD);
        }
        y++;
        if (withBars && y < rows - 1)
            drawBar(w, y++, 2, innerW - 2, pct, clr);
    };

    char buf[20];

    int o2clr = (g_ls.o2Pct < 19.f || g_ls.o2Pct > 24.f) ? C_CRIT :
                (g_ls.o2Pct < 19.5f || g_ls.o2Pct > 23.5f) ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%4.1f%%", g_ls.o2Pct);
    lsRow("O2 LEVEL", buf, (g_ls.o2Pct - 15.f) / 12.f * 100.f, o2clr);

    int co2clr = g_ls.co2Ppm > 2000.f ? C_CRIT : g_ls.co2Ppm > 1000.f ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%.0fppm", g_ls.co2Ppm);
    lsRow("CO2", buf, g_ls.co2Ppm / 5000.f * 100.f, co2clr);

    int prclr = (g_ls.pressureKPa < 95.f || g_ls.pressureKPa > 108.f) ? C_CRIT :
                (g_ls.pressureKPa < 99.f || g_ls.pressureKPa > 105.f) ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%.1fkPa", g_ls.pressureKPa);
    lsRow("PRESSURE", buf, (g_ls.pressureKPa - 85.f) / 30.f * 100.f, prclr);

    int tmpclr = (g_ls.tempC < 16.f || g_ls.tempC > 28.f) ? C_CRIT :
                 (g_ls.tempC < 19.f || g_ls.tempC > 24.f) ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%4.1f C", g_ls.tempC);
    lsRow("CABIN TEMP", buf, (g_ls.tempC - 10.f) / 30.f * 100.f, tmpclr);

    int humclr = (g_ls.humidity < 20.f || g_ls.humidity > 80.f) ? C_CRIT :
                 (g_ls.humidity < 30.f || g_ls.humidity > 70.f) ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%4.1f%%", g_ls.humidity);
    lsRow("HUMIDITY", buf, g_ls.humidity, humclr);

    int radclr = g_ls.radUsvhr > 50.f ? C_CRIT : g_ls.radUsvhr > 10.f ? C_WARN : C_BRIGHT;
    std::snprintf(buf, sizeof(buf), "%.1fuSv/h", g_ls.radUsvhr);
    lsRow("RADIATION", buf, g_ls.radUsvhr / 10.f * 100.f, radclr);

    if (y < rows - 1) {
        int ccl = g_ls.crewOnline == g_ls.crewTotal ? C_BRIGHT : C_WARN;
        wattron(w, COLOR_PAIR(C_DIM) | A_DIM);
        mvwprintw(w, y, 2, "CREW ONLINE");
        wattroff(w, COLOR_PAIR(C_DIM) | A_DIM);
        std::snprintf(buf, sizeof(buf), "%d/%d", g_ls.crewOnline, g_ls.crewTotal);
        wattron(w, COLOR_PAIR(ccl) | A_BOLD);
        mvwprintw(w, y, cols - 1 - (int)strlen(buf), "%s", buf);
        wattroff(w, COLOR_PAIR(ccl) | A_BOLD);
    }

    wnoutrefresh(w);
}

// ── Main ──────────────────────────────────────────────────────────────────────
int main() {
    initscr();
    cbreak();
    noecho();
    nodelay(stdscr, TRUE);
    keypad(stdscr, TRUE);
    curs_set(0);

    if (!has_colors()) {
        endwin();
        fprintf(stderr, "Terminal does not support colors.\n");
        return 1;
    }
    start_color();
    use_default_colors();

    init_pair(C_NORMAL, COLOR_GREEN,  COLOR_BLACK);
    init_pair(C_BRIGHT, COLOR_GREEN,  COLOR_BLACK);
    init_pair(C_WARN,   COLOR_YELLOW, COLOR_BLACK);
    init_pair(C_CRIT,   COLOR_RED,    COLOR_BLACK);
    init_pair(C_ACCENT, COLOR_CYAN,   COLOR_BLACK);
    init_pair(C_DIM,    COLOR_GREEN,  COLOR_BLACK);

    wbkgd(stdscr, COLOR_PAIR(C_NORMAL));
    werase(stdscr);
    wnoutrefresh(stdscr);

    initSystems();
    initTacticalState();
    initLog();

    int rows, cols;
    getmaxyx(stdscr, rows, cols);
    Layout layout = makeLayout(rows, cols);

    WINDOW* hdrW  = nullptr;
    WINDOW* sysW_ = nullptr;
    WINDOW* logW_ = nullptr;
    WINDOW* hdW_  = nullptr;
    WINDOW* tacW_ = nullptr;
    WINDOW* lsW_  = nullptr;

    if (layout.usable) {
        hdrW  = newwin(layout.headerH, layout.cols, 0, 0);
        sysW_ = newwin(layout.bodyH, layout.sysW, layout.bodyY, 0);
        logW_ = newwin(layout.bodyH, layout.logW, layout.bodyY, layout.sysW);
        hdW_  = newwin(layout.hdH, layout.hdW, layout.bodyY, layout.sysW + layout.logW);
        tacW_ = newwin(layout.tacH, layout.hdW, layout.bodyY + layout.hdH, layout.sysW + layout.logW);
        lsW_  = newwin(layout.lsH, layout.hdW, layout.bodyY + layout.hdH + layout.tacH, layout.sysW + layout.logW);
    }

    auto t0 = std::chrono::steady_clock::now();

    while (g_running) {
        auto now = std::chrono::steady_clock::now();
        long ms  = std::chrono::duration_cast<std::chrono::milliseconds>(now - t0).count();
        long long nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            now.time_since_epoch()).count();

        if (ms >= 100) {
            t0 = now;
            updateSystems();
            updateHyperdrive();
            updateLifeSupport();
            getmaxyx(stdscr, rows, cols);
            layout = makeLayout(rows, cols);
            if (layout.usable && hdrW && sysW_ && logW_ && hdW_ && tacW_ && lsW_) {
                drawHeader(hdrW);
                drawSystems(sysW_);
                drawLog(logW_);
                drawHyperdrive(hdW_);
                drawTactical(tacW_);
                drawLifeSupport(lsW_);
                drawCommandPalette(rows, cols);
                drawPaDialog(rows, cols);
                doupdate();
            } else {
                drawResizePrompt(rows, cols);
            }
        }

        pumpAudio(nowMs);
        pumpFlash();

        int ch = getch();
        if (g_paDialogVisible) {
            if (ch != ERR) g_paDialogVisible = false;
            continue;
        }
        if (g_inputMode != INPUT_NONE) {
            if (ch == 27) {                          // ESC – cancel
                g_inputMode = INPUT_NONE;
                g_inputBuf.clear();
            } else if (ch == '\n' || ch == '\r') {   // Enter – commit
                bool slashMode = !trimCopy(g_inputBuf).empty() && trimCopy(g_inputBuf)[0] == '/';
                std::string cmd = normalizeCommand(g_inputBuf);
                if (!cmd.empty()) {
                    if (g_inputMode == INPUT_PA_ANNOUNCE) {
                        g_paMessage = cmd;
                        addLog("PA-SYS ", ("Broadcast queued: " + g_paMessage).c_str());
                        addAlertLog("PA-SYS ", "Shipwide public announcement transmitted.", 1);
                        g_paDialogVisible = true;
                    } else if (cmd == "pa" || slashMode) {
                        if (!executeSlashCommand(cmd))
                            addLog("CMDR   ", cmd.c_str());
                    } else {
                        addLog("CMDR   ", cmd.c_str());
                    }
                }
                g_inputBuf.clear();
                g_inputMode = INPUT_NONE;
            } else if (ch == KEY_BACKSPACE || ch == 127 || ch == 8) {
                if (!g_inputBuf.empty()) g_inputBuf.pop_back();
            } else if (ch >= 32 && ch < 127) {
                if ((int)g_inputBuf.size() < 120)
                    g_inputBuf += (char)ch;
            }
            continue;
        }
        switch (ch) {
        case 'q': case 'Q':
            g_running = false;
            break;
        case 't': case 'T':
            g_inputMode = INPUT_LOG;
            g_inputBuf.clear();
            break;
        case 'h': case 'H':
            if (!g_hd.engaged) {
                g_hd.engaged = true;
                g_hd.status  = "CHARGING";
                addAlertLog("HYPDRV ", ">> Hyperdrive sequence INITIATED. Charging warp core...", 1);
            }
            break;
        case 's': case 'S':
            if (g_hd.engaged) {
                g_hd.engaged = false;
                addAlertLog("HYPDRV ", "Hyperdrive sequence aborted. Core cooling down.", 1);
            }
            break;
        case 'm': case 'M':
            toggleAudioMute();
            break;
        case KEY_RESIZE:
            getmaxyx(stdscr, rows, cols);
            layout = makeLayout(rows, cols);
            if (layout.usable) {
                if (!hdrW) {
                    hdrW  = newwin(layout.headerH, layout.cols, 0, 0);
                    sysW_ = newwin(layout.bodyH, layout.sysW, layout.bodyY, 0);
                    logW_ = newwin(layout.bodyH, layout.logW, layout.bodyY, layout.sysW);
                    hdW_  = newwin(layout.hdH, layout.hdW, layout.bodyY, layout.sysW + layout.logW);
                    tacW_ = newwin(layout.tacH, layout.hdW, layout.bodyY + layout.hdH, layout.sysW + layout.logW);
                    lsW_  = newwin(layout.lsH, layout.hdW, layout.bodyY + layout.hdH + layout.tacH, layout.sysW + layout.logW);
                } else {
                    wresize(hdrW,  layout.headerH, layout.cols);
                    wresize(sysW_, layout.bodyH, layout.sysW);
                    wresize(logW_, layout.bodyH, layout.logW);
                    wresize(hdW_,  layout.hdH, layout.hdW);
                    wresize(tacW_, layout.tacH, layout.hdW);
                    wresize(lsW_,  layout.lsH, layout.hdW);
                    mvwin(logW_, layout.bodyY, layout.sysW);
                    mvwin(hdW_,  layout.bodyY, layout.sysW + layout.logW);
                    mvwin(tacW_, layout.bodyY + layout.hdH, layout.sysW + layout.logW);
                    mvwin(lsW_,  layout.bodyY + layout.hdH + layout.tacH, layout.sysW + layout.logW);
                }
            } else if (hdrW) {
                delwin(hdrW);
                delwin(sysW_);
                delwin(logW_);
                delwin(hdW_);
                delwin(tacW_);
                delwin(lsW_);
                hdrW = sysW_ = logW_ = hdW_ = tacW_ = lsW_ = nullptr;
            }
            clearok(curscr, TRUE);
            break;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (hdrW) {
        delwin(hdrW);
        delwin(sysW_);
        delwin(logW_);
        delwin(hdW_);
        delwin(tacW_);
        delwin(lsW_);
    }
    endwin();

    printf("\n>> NEBULA-7 CONTROL BRIDGE OFFLINE <<\n\n");
    return 0;
}
