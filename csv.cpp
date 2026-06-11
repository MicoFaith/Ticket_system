/*
 * ============================================================
 *  Smart Parking Management System -- Kigali City
 *  Compatible with: Dev C++ (MinGW), GCC, Clang, MSVC
 *  Standard: C++11
 * ============================================================
 *
 * PERSISTENCE (CSV FILES):
 *  parking_history.csv  -- one row per completed transaction.
 *                          Appended on every vehicle exit so
 *                          a crash never loses a paid record.
 *  active_sessions.csv  -- snapshot of vehicles still parked.
 *                          Rewritten on every entry/exit so
 *                          the program can resume correctly
 *                          after a restart.
 *  parking_slots.csv    -- all configured slots (status too).
 *                          Rewritten whenever a slot is added
 *                          or its status changes.
 *
 *  On startup the system loads all three files automatically.
 *  Files are created if they do not exist yet.
 *
 * CSV SAFETY:
 *  - Field values that contain a comma are wrapped in quotes.
 *  - Each file starts with a header row.
 *  - Lines with wrong field counts are skipped with a warning.
 *
 * DATA STRUCTURE CHOICES:
 *  slots_          -> std::map<string, ParkingSlot>
 *  activeSessions_ -> std::map<string, ActiveSession>
 *  slotByType_     -> std::map<VehicleType, vector<string>>
 *  history_        -> std::vector<CompletedRecord>
 *  rates_          -> std::map<VehicleType, long long>
 *
 * OOP: Encapsulation, Abstraction, Inheritance, Polymorphism
 * ============================================================
 */

#include <cctype>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

/* =========================================================
   FILE NAMES
   ========================================================= */
static const char* FILE_HISTORY  = "parking_history.csv";
static const char* FILE_SESSIONS = "active_sessions.csv";
static const char* FILE_SLOTS    = "parking_slots.csv";

/* =========================================================
   UTILITY FUNCTIONS
   ========================================================= */

template<typename T>
std::string toStr(T val) {
    std::ostringstream oss;
    oss << val;
    return oss.str();
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string toUpper(std::string s) {
    for (size_t i = 0; i < s.size(); i++)
        s[i] = (char)toupper((unsigned char)s[i]);
    return s;
}

/* Wrap a CSV field in quotes if it contains a comma */
std::string csvField(const std::string& s) {
    if (s.find(',') != std::string::npos)
        return "\"" + s + "\"";
    return s;
}

/* Split a CSV line into fields (handles quoted fields with commas) */
std::vector<std::string> splitCSV(const std::string& line) {
    std::vector<std::string> fields;
    std::string cur;
    bool inQuote = false;
    for (size_t i = 0; i < line.size(); i++) {
        char c = line[i];
        if (c == '"') {
            inQuote = !inQuote;
        } else if (c == ',' && !inQuote) {
            fields.push_back(trim(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    fields.push_back(trim(cur));
    return fields;
}

/* Format time_t as "YYYY-MM-DD HH:MM:SS" */
std::string formatTime(time_t t) {
    struct tm* ti = localtime(&t);
    if (!ti) return "N/A";
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", ti);
    return std::string(buf);
}

/* Parse "YYYY-MM-DD HH:MM:SS" back to time_t. Returns 0 on failure. */
time_t parseTime(const std::string& s) {
    struct tm t;
    t.tm_isdst = -1;
    t.tm_year = t.tm_mon = t.tm_mday = 0;
    t.tm_hour = t.tm_min = t.tm_sec  = 0;
    if (s.size() < 19) return 0;
    std::istringstream ss(s);
    char dash, colon, space;
    int year, mon, day, hour, min, sec;
    if (!(ss >> year >> dash >> mon >> dash >> day
             >> space >> hour >> colon >> min >> colon >> sec))
        return 0;
    t.tm_year = year - 1900;
    t.tm_mon  = mon  - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min  = min;
    t.tm_sec  = sec;
    return mktime(&t);
}

/* Ceiling division: partial hour billed as full hour */
long long ceilHours(long long totalMinutes) {
    if (totalMinutes <= 0) return 1;
    return (totalMinutes + 59) / 60;
}

void printLine(char ch, int len) {
    for (int i = 0; i < len; i++) std::cout << ch;
    std::cout << "\n";
}

/* Safe integer menu input */
int getMenuChoice(int lo, int hi) {
    int choice;
    while (true) {
        std::cout << "Enter choice [" << lo << "-" << hi << "]: ";
        if (std::cin >> choice) {
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            if (choice >= lo && choice <= hi) return choice;
            std::cout << "  [!] Please enter a number between "
                      << lo << " and " << hi << ".\n";
        } else {
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            std::cout << "  [!] Invalid input. Numbers only.\n";
        }
    }
}

/* Safe positive long input */
long long getPositiveLong(const std::string& prompt) {
    long long val;
    while (true) {
        std::cout << prompt;
        if (std::cin >> val) {
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            if (val > 0) return val;
            std::cout << "  [!] Must be greater than 0.\n";
        } else {
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            std::cout << "  [!] Invalid input. Numbers only.\n";
        }
    }
}

/* =========================================================
   INPUT VALIDATORS
   ========================================================= */

/* Slot ID: letters/digits/hyphens, 1-10 chars,
   must have at least one letter or digit,
   cannot start or end with a hyphen.
   Digits-only (101), alphanumeric (A1), mixed (P2-05) all OK. */
bool isValidSlotId(const std::string& s) {
    if (s.empty() || s.size() > 10) return false;
    bool hasAlnum = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (isalnum((unsigned char)c)) { hasAlnum = true; continue; }
        if (c == '-') continue;
        return false;
    }
    if (s[0] == '-' || s[s.size()-1] == '-') return false;
    return hasAlnum;
}

/* Zone: letters/digits/spaces/hyphens, must contain >= 1 letter */
bool isValidZone(const std::string& s) {
    if (s.empty()) return false;
    bool hasLetter = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (isalpha((unsigned char)c))  { hasLetter = true; continue; }
        if (isdigit((unsigned char)c))  continue;
        if (c == ' ' || c == '-')       continue;
        return false;
    }
    return hasLetter;
}

/* Strip spaces and hyphens from plate before validation */
std::string stripPlate(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++)
        if (s[i] != ' ' && s[i] != '-') out += s[i];
    return out;
}

/* Plate (already stripped): letters+digits, 2-12 chars,
   must have at least one letter AND one digit */
bool isValidPlate(const std::string& stripped) {
    if (stripped.size() < 2 || stripped.size() > 12) return false;
    bool hasLetter = false, hasDigit = false;
    for (size_t i = 0; i < stripped.size(); i++) {
        if (isalpha((unsigned char)stripped[i])) { hasLetter = true; continue; }
        if (isdigit((unsigned char)stripped[i])) { hasDigit  = true; continue; }
        return false;
    }
    return hasLetter && hasDigit;
}

/* =========================================================
   ENUMS
   ========================================================= */

enum VehicleType { MOTORCYCLE = 0, CAR = 1, TRUCK = 2, UNKNOWN_TYPE = 3 };
enum SlotStatus  { AVAILABLE  = 0, OCCUPIED = 1 };

static const long long DEFAULT_RATE_MOTORCYCLE = 500;
static const long long DEFAULT_RATE_CAR        = 1000;
static const long long DEFAULT_RATE_TRUCK      = 2000;

std::string vehicleTypeToStr(VehicleType t) {
    if (t == MOTORCYCLE) return "Motorcycle";
    if (t == CAR)        return "Car";
    if (t == TRUCK)      return "Truck";
    return "Unknown";
}

/* Accepts any case: car / CAR / Car / cAr */
VehicleType strToVehicleType(const std::string& s) {
    std::string u = toUpper(trim(s));
    if (u == "MOTORCYCLE" || u == "MOTO") return MOTORCYCLE;
    if (u == "CAR")                        return CAR;
    if (u == "TRUCK")                      return TRUCK;
    return UNKNOWN_TYPE;
}

std::string slotStatusToStr(SlotStatus st) {
    return (st == AVAILABLE) ? "Available" : "Occupied";
}
SlotStatus strToSlotStatus(const std::string& s) {
    return (toUpper(trim(s)) == "OCCUPIED") ? OCCUPIED : AVAILABLE;
}

/* =========================================================
   OOP HIERARCHY -- Vehicle
   ========================================================= */

class VehicleBase {
public:
    VehicleBase(const std::string& plate, VehicleType type)
        : plate_(plate), type_(type) {}
    virtual ~VehicleBase() {}
    const std::string& plate() const { return plate_; }
    VehicleType        type()  const { return type_;  }
    virtual std::string label() const = 0;
private:
    std::string plate_;
    VehicleType type_;
};

class Motorcycle : public VehicleBase {
public:
    Motorcycle(const std::string& p) : VehicleBase(p, MOTORCYCLE) {}
    std::string label() const { return "Motorcycle"; }
};
class Car : public VehicleBase {
public:
    Car(const std::string& p) : VehicleBase(p, CAR) {}
    std::string label() const { return "Car"; }
};
class Truck : public VehicleBase {
public:
    Truck(const std::string& p) : VehicleBase(p, TRUCK) {}
    std::string label() const { return "Truck"; }
};

/* =========================================================
   DATA RECORD STRUCTS
   ========================================================= */

struct ParkingSlot {
    std::string id;
    VehicleType supportedType;
    std::string zone;
    SlotStatus  status;
    ParkingSlot() : supportedType(UNKNOWN_TYPE), status(AVAILABLE) {}
    ParkingSlot(const std::string& i, VehicleType t, const std::string& z)
        : id(i), supportedType(t), zone(z), status(AVAILABLE) {}
};

struct ActiveSession {
    std::string plate;
    VehicleType vehicleType;
    std::string slotId;
    time_t      entryTime;
    ActiveSession() : vehicleType(UNKNOWN_TYPE), entryTime(0) {}
};

struct CompletedRecord {
    std::string plate;
    VehicleType vehicleType;
    std::string slotId;
    std::string zone;
    time_t      entryTime;
    time_t      exitTime;
    long long   durationMinutes;
    long long   billableHours;
    long long   rateUsed;
    long long   totalFee;
    CompletedRecord()
        : vehicleType(UNKNOWN_TYPE), entryTime(0), exitTime(0),
          durationMinutes(0), billableHours(0), rateUsed(0), totalFee(0) {}
};

/* =========================================================
   CSV PERSISTENCE HELPERS  (free functions)
   ========================================================= */

/* -- parking_history.csv --
   Headers: Plate,VehicleType,SlotID,Zone,EntryTime,ExitTime,
            DurationMin,BillableHours,RateRWF,TotalFeeRWF       */

void appendHistoryRecord(const CompletedRecord& r) {
    /* Check if file is new so we can write the header first */
    bool needHeader = false;
    {
        std::ifstream test(FILE_HISTORY);
        needHeader = !test.good();
    }
    std::ofstream f(FILE_HISTORY, std::ios::app);
    if (!f.is_open()) {
        std::cout << "  [!] Warning: could not write to "
                  << FILE_HISTORY << "\n";
        return;
    }
    if (needHeader)
        f << "Plate,VehicleType,SlotID,Zone,EntryTime,ExitTime,"
             "DurationMin,BillableHours,RateRWF,TotalFeeRWF\n";

    f << csvField(r.plate)                        << ","
      << csvField(vehicleTypeToStr(r.vehicleType)) << ","
      << csvField(r.slotId)                        << ","
      << csvField(r.zone)                          << ","
      << csvField(formatTime(r.entryTime))          << ","
      << csvField(formatTime(r.exitTime))           << ","
      << r.durationMinutes                          << ","
      << r.billableHours                            << ","
      << r.rateUsed                                 << ","
      << r.totalFee                                 << "\n";
}

/* Load history from CSV into vector (called at startup) */
void loadHistory(std::vector<CompletedRecord>& history) {
    std::ifstream f(FILE_HISTORY);
    if (!f.is_open()) return;          /* file doesn't exist yet -- that's fine */

    std::string line;
    std::getline(f, line);             /* skip header */
    int lineNum = 1;
    while (std::getline(f, line)) {
        lineNum++;
        if (trim(line).empty()) continue;
        std::vector<std::string> fields = splitCSV(line);
        if (fields.size() != 10) {
            std::cout << "  [!] Skipping malformed history line "
                      << lineNum << " in " << FILE_HISTORY << "\n";
            continue;
        }
        CompletedRecord r;
        r.plate           = fields[0];
        r.vehicleType     = strToVehicleType(fields[1]);
        r.slotId          = fields[2];
        r.zone            = fields[3];
        r.entryTime       = parseTime(fields[4]);
        r.exitTime        = parseTime(fields[5]);
        r.durationMinutes = (long long)atol(fields[6].c_str());
        r.billableHours   = (long long)atol(fields[7].c_str());
        r.rateUsed        = (long long)atol(fields[8].c_str());
        r.totalFee        = (long long)atol(fields[9].c_str());

        if (r.vehicleType == UNKNOWN_TYPE || r.entryTime == 0) {
            std::cout << "  [!] Skipping invalid history record at line "
                      << lineNum << "\n";
            continue;
        }
        history.push_back(r);
    }
    if (!history.empty())
        std::cout << "  [i] Loaded " << history.size()
                  << " history record(s) from " << FILE_HISTORY << "\n";
}

/* -- active_sessions.csv --
   Headers: Plate,VehicleType,SlotID,EntryTime
   Rewritten completely on every change.                         */

void saveActiveSessions(const std::map<std::string, ActiveSession>& sessions) {
    std::ofstream f(FILE_SESSIONS);   /* truncate and rewrite */
    if (!f.is_open()) {
        std::cout << "  [!] Warning: could not write to "
                  << FILE_SESSIONS << "\n";
        return;
    }
    f << "Plate,VehicleType,SlotID,EntryTime\n";
    std::map<std::string, ActiveSession>::const_iterator it;
    for (it = sessions.begin(); it != sessions.end(); ++it) {
        const ActiveSession& s = it->second;
        f << csvField(s.plate)                        << ","
          << csvField(vehicleTypeToStr(s.vehicleType)) << ","
          << csvField(s.slotId)                        << ","
          << csvField(formatTime(s.entryTime))          << "\n";
    }
}

/* Load active sessions at startup */
void loadActiveSessions(std::map<std::string, ActiveSession>& sessions) {
    std::ifstream f(FILE_SESSIONS);
    if (!f.is_open()) return;

    std::string line;
    std::getline(f, line);             /* skip header */
    int lineNum = 1, count = 0;
    while (std::getline(f, line)) {
        lineNum++;
        if (trim(line).empty()) continue;
        std::vector<std::string> fields = splitCSV(line);
        if (fields.size() != 4) {
            std::cout << "  [!] Skipping malformed session line "
                      << lineNum << " in " << FILE_SESSIONS << "\n";
            continue;
        }
        ActiveSession s;
        s.plate       = fields[0];
        s.vehicleType = strToVehicleType(fields[1]);
        s.slotId      = fields[2];
        s.entryTime   = parseTime(fields[3]);

        if (s.vehicleType == UNKNOWN_TYPE || s.entryTime == 0
                || s.plate.empty() || s.slotId.empty()) {
            std::cout << "  [!] Skipping invalid session record at line "
                      << lineNum << "\n";
            continue;
        }
        sessions[s.plate] = s;
        count++;
    }
    if (count > 0)
        std::cout << "  [i] Resumed " << count
                  << " active session(s) from " << FILE_SESSIONS << "\n";
}

/* -- parking_slots.csv --
   Headers: SlotID,VehicleType,Zone,Status
   Rewritten completely whenever slot data changes.              */

void saveSlots(const std::map<std::string, ParkingSlot>& slots) {
    std::ofstream f(FILE_SLOTS);
    if (!f.is_open()) {
        std::cout << "  [!] Warning: could not write to "
                  << FILE_SLOTS << "\n";
        return;
    }
    f << "SlotID,VehicleType,Zone,Status\n";
    std::map<std::string, ParkingSlot>::const_iterator it;
    for (it = slots.begin(); it != slots.end(); ++it) {
        const ParkingSlot& s = it->second;
        f << csvField(s.id)                           << ","
          << csvField(vehicleTypeToStr(s.supportedType)) << ","
          << csvField(s.zone)                           << ","
          << csvField(slotStatusToStr(s.status))        << "\n";
    }
}

/* Load slots at startup */
void loadSlots(std::map<std::string, ParkingSlot>& slots,
               std::map<VehicleType, std::vector<std::string> >& slotByType) {
    std::ifstream f(FILE_SLOTS);
    if (!f.is_open()) return;

    std::string line;
    std::getline(f, line);
    int lineNum = 1, count = 0;
    while (std::getline(f, line)) {
        lineNum++;
        if (trim(line).empty()) continue;
        std::vector<std::string> fields = splitCSV(line);
        if (fields.size() != 4) {
            std::cout << "  [!] Skipping malformed slot line "
                      << lineNum << " in " << FILE_SLOTS << "\n";
            continue;
        }
        ParkingSlot s;
        s.id            = fields[0];
        s.supportedType = strToVehicleType(fields[1]);
        s.zone          = fields[2];
        s.status        = strToSlotStatus(fields[3]);

        if (s.id.empty() || s.supportedType == UNKNOWN_TYPE) {
            std::cout << "  [!] Skipping invalid slot record at line "
                      << lineNum << "\n";
            continue;
        }
        slots[s.id] = s;
        slotByType[s.supportedType].push_back(s.id);
        count++;
    }
    if (count > 0)
        std::cout << "  [i] Loaded " << count
                  << " slot(s) from " << FILE_SLOTS << "\n";
}

/* =========================================================
   PARKING MANAGER
   ========================================================= */

class ParkingManager {
public:
    ParkingManager() {
        rates_[MOTORCYCLE] = DEFAULT_RATE_MOTORCYCLE;
        rates_[CAR]        = DEFAULT_RATE_CAR;
        rates_[TRUCK]      = DEFAULT_RATE_TRUCK;
    }

    /* Load all persisted data from CSV files (call once at startup) */
    void loadFromFiles() {
        loadSlots(slots_, slotByType_);
        loadActiveSessions(activeSessions_);
        loadHistory(history_);

        /* Mark slots that have an active session as Occupied,
           in case the file was manually edited or had a mismatch */
        std::map<std::string, ActiveSession>::const_iterator it;
        for (it = activeSessions_.begin(); it != activeSessions_.end(); ++it) {
            const std::string& sid = it->second.slotId;
            if (slots_.count(sid))
                slots_[sid].status = OCCUPIED;
        }
    }

    /* -------------------------------------------------------
       TASK 1: Add a parking slot
       ------------------------------------------------------- */
    bool addSlot(const std::string& rawId, VehicleType vtype,
                 const std::string& rawZone) {
        std::string id   = trim(rawId);
        std::string zone = trim(rawZone);

        if (!isValidSlotId(id)) {
            std::cout << "  [!] Invalid Slot ID.\n"
                         "      Allowed formats:\n"
                         "        Numbers only : 1  101  205\n"
                         "        Alphanumeric : A1  B203  GF01  Level2-B\n"
                         "        With hyphens : P2-05  A-01\n"
                         "      Max 10 chars. Cannot start or end with a hyphen.\n";
            return false;
        }
        if (vtype == UNKNOWN_TYPE) {
            std::cout << "  [!] Invalid vehicle type.\n";
            return false;
        }
        if (!isValidZone(zone)) {
            std::cout << "  [!] Invalid Zone.\n"
                         "      Must contain at least one letter.\n"
                         "      Allowed: letters, digits, spaces, hyphens.\n"
                         "      Examples: Zone-A  North Block  P2  Level 3B\n"
                         "      Not allowed: digits only (e.g. 123)\n";
            return false;
        }
        if (slots_.count(id)) {
            std::cout << "  [!] Slot ID " << id << " already exists.\n";
            return false;
        }

        slots_[id] = ParkingSlot(id, vtype, zone);
        slotByType_[vtype].push_back(id);
        saveSlots(slots_);             /* persist immediately */

        std::cout << "  [+] Slot " << id
                  << " | Type: " << vehicleTypeToStr(vtype)
                  << " | Zone: " << zone << " | Status: Available\n";
        return true;
    }

    /* -------------------------------------------------------
       TASK 2: Vehicle entry
       ------------------------------------------------------- */
    bool vehicleEntry(const std::string& rawPlate, VehicleType vtype) {
        std::string plate = toUpper(stripPlate(trim(rawPlate)));

        if (!isValidPlate(plate)) {
            std::cout << "  [!] Invalid plate number.\n"
                         "      Rules: mix of letters and digits required,\n"
                         "      2-12 characters (hyphens/spaces are ignored).\n"
                         "      Examples: RAB123A  KAB-123A  \"RAB 123 A\"\n";
            return false;
        }
        if (vtype == UNKNOWN_TYPE) {
            std::cout << "  [!] Invalid vehicle type.\n";
            return false;
        }
        if (slots_.empty()) {
            std::cout << "  [!] No slots configured yet. Add slots first (option 1).\n";
            return false;
        }
        if (activeSessions_.count(plate)) {
            std::cout << "  [!] Vehicle " << plate
                      << " is already parked in slot "
                      << activeSessions_[plate].slotId << ".\n";
            return false;
        }

        std::string slotId = findAvailableSlot(vtype);
        if (slotId.empty()) {
            std::cout << "  [!] No available slot for "
                      << vehicleTypeToStr(vtype)
                      << ". Parking lot is full for this vehicle type.\n";
            return false;
        }

        /* Mark occupied before creating session */
        slots_[slotId].status = OCCUPIED;

        time_t now = time(NULL);
        ActiveSession session;
        session.plate       = plate;
        session.vehicleType = vtype;
        session.slotId      = slotId;
        session.entryTime   = now;
        activeSessions_[plate] = session;

        /* Persist both slot status and sessions */
        saveSlots(slots_);
        saveActiveSessions(activeSessions_);

        printLine('=', 54);
        std::cout << "  VEHICLE ENTRY RECORDED\n";
        printLine('-', 54);
        std::cout << "  Plate      : " << plate << "\n";
        std::cout << "  Type       : " << vehicleTypeToStr(vtype) << "\n";
        std::cout << "  Slot       : " << slotId << "\n";
        std::cout << "  Zone       : " << slots_[slotId].zone << "\n";
        std::cout << "  Entry Time : " << formatTime(now)
                  << "  (recorded automatically)\n";
        printLine('=', 54);
        return true;
    }

    /* -------------------------------------------------------
       TASK 3 + 4: Vehicle exit
       ------------------------------------------------------- */
    bool vehicleExit(const std::string& rawPlate) {
        std::string plate = toUpper(stripPlate(trim(rawPlate)));

        if (!isValidPlate(plate)) {
            std::cout << "  [!] Invalid plate number format.\n";
            return false;
        }
        if (!activeSessions_.count(plate)) {
            std::cout << "  [!] No active parking session found for "
                      << plate << ".\n";
            return false;
        }

        ActiveSession session = activeSessions_[plate];
        time_t exitTime  = time(NULL);
        time_t entryTime = session.entryTime;

        if (exitTime <= entryTime) {
            std::cout << "  [!] Exit time is not after entry time. "
                         "Check system clock.\n";
            return false;
        }

        long long totalSeconds  = (long long)(exitTime - entryTime);
        long long totalMinutes  = (totalSeconds + 59) / 60;
        long long billableHours = ceilHours(totalMinutes);
        long long rate          = currentRate(session.vehicleType);
        long long totalFee      = billableHours * rate;

        CompletedRecord rec;
        rec.plate           = plate;
        rec.vehicleType     = session.vehicleType;
        rec.slotId          = session.slotId;
        rec.zone            = slots_.count(session.slotId)
                                ? slots_[session.slotId].zone : "N/A";
        rec.entryTime       = entryTime;
        rec.exitTime        = exitTime;
        rec.durationMinutes = totalMinutes;
        rec.billableHours   = billableHours;
        rec.rateUsed        = rate;
        rec.totalFee        = totalFee;

        /* Release slot */
        if (slots_.count(session.slotId))
            slots_[session.slotId].status = AVAILABLE;

        /* Erase session first, then push to history */
        activeSessions_.erase(plate);
        history_.push_back(rec);

        /* Persist: append to history, rewrite sessions and slots */
        appendHistoryRecord(rec);          /* append -- never rewrites old data */
        saveActiveSessions(activeSessions_);
        saveSlots(slots_);

        printReceipt(rec);
        return true;
    }

    /* -------------------------------------------------------
       TASK 3: Update rate
       ------------------------------------------------------- */
    bool updateRate(VehicleType vtype, long long newRate) {
        if (vtype == UNKNOWN_TYPE) {
            std::cout << "  [!] Invalid vehicle type.\n";
            return false;
        }
        if (newRate <= 0) {
            std::cout << "  [!] Rate must be greater than 0 RWF.\n";
            return false;
        }
        long long oldRate = rates_[vtype];
        rates_[vtype] = newRate;
        std::cout << "  [+] Rate updated for " << vehicleTypeToStr(vtype)
                  << ": " << oldRate << " RWF/hr  -->  "
                  << newRate << " RWF/hr\n";
        std::cout << "  [i] Only future vehicle exits are affected.\n"
                     "      Completed transactions remain unchanged.\n";
        return true;
    }

    /* -------------------------------------------------------
       REPORTS
       ------------------------------------------------------- */

    void reportAllSlots() const {
        printLine('=', 60);
        std::cout << "  ALL PARKING SLOTS\n";
        printLine('-', 60);
        std::cout << std::left
                  << std::setw(10) << "Slot ID"
                  << std::setw(14) << "Vehicle Type"
                  << std::setw(18) << "Zone"
                  << "Status\n";
        printLine('-', 60);
        if (slots_.empty()) {
            std::cout << "  (No slots configured yet)\n";
        } else {
            std::map<std::string, ParkingSlot>::const_iterator it;
            for (it = slots_.begin(); it != slots_.end(); ++it) {
                const ParkingSlot& s = it->second;
                std::cout << std::left
                          << std::setw(10) << s.id
                          << std::setw(14) << vehicleTypeToStr(s.supportedType)
                          << std::setw(18) << s.zone
                          << slotStatusToStr(s.status) << "\n";
            }
        }
        printLine('-', 60);
        std::cout << "  Total: " << slots_.size() << " slot(s)\n\n";
    }

    void reportAvailableSlots() const {
        printLine('=', 60);
        std::cout << "  AVAILABLE PARKING SLOTS\n";
        printLine('-', 60);
        std::cout << std::left
                  << std::setw(10) << "Slot ID"
                  << std::setw(14) << "Vehicle Type"
                  << std::setw(18) << "Zone"
                  << "Status\n";
        printLine('-', 60);
        int count = 0;
        std::map<std::string, ParkingSlot>::const_iterator it;
        for (it = slots_.begin(); it != slots_.end(); ++it) {
            const ParkingSlot& s = it->second;
            if (s.status == AVAILABLE) {
                std::cout << std::left
                          << std::setw(10) << s.id
                          << std::setw(14) << vehicleTypeToStr(s.supportedType)
                          << std::setw(18) << s.zone
                          << "Available\n";
                count++;
            }
        }
        if (count == 0)
            std::cout << "  (No available slots at this time)\n";
        printLine('-', 60);
        std::cout << "  Total available: " << count << "\n\n";
    }

    void reportParkedVehicles() const {
        printLine('=', 60);
        std::cout << "  CURRENTLY PARKED VEHICLES\n";
        printLine('-', 60);
        std::cout << std::left
                  << std::setw(12) << "Plate"
                  << std::setw(14) << "Type"
                  << std::setw(10) << "Slot"
                  << "Entry Time\n";
        printLine('-', 60);
        if (activeSessions_.empty()) {
            std::cout << "  (No vehicles currently parked)\n";
        } else {
            std::map<std::string, ActiveSession>::const_iterator it;
            for (it = activeSessions_.begin(); it != activeSessions_.end(); ++it) {
                const ActiveSession& s = it->second;
                std::cout << std::left
                          << std::setw(12) << s.plate
                          << std::setw(14) << vehicleTypeToStr(s.vehicleType)
                          << std::setw(10) << s.slotId
                          << formatTime(s.entryTime) << "\n";
            }
        }
        printLine('-', 60);
        std::cout << "  Total parked: "
                  << activeSessions_.size() << " vehicle(s)\n\n";
    }

    void reportHistory() const {
        printLine('=', 60);
        std::cout << "  PARKING HISTORY (Completed Sessions)\n";
        printLine('=', 60);
        if (history_.empty()) {
            std::cout << "  (No completed parking records yet)\n\n";
            return;
        }
        for (size_t i = 0; i < history_.size(); i++) {
            const CompletedRecord& r = history_[i];
            std::cout << "  Record #" << (i + 1) << "\n";
            std::cout << "    Plate         : " << r.plate << "\n";
            std::cout << "    Vehicle Type  : "
                      << vehicleTypeToStr(r.vehicleType) << "\n";
            std::cout << "    Slot / Zone   : "
                      << r.slotId << " / " << r.zone << "\n";
            std::cout << "    Entry Time    : "
                      << formatTime(r.entryTime) << "\n";
            std::cout << "    Exit Time     : "
                      << formatTime(r.exitTime) << "\n";
            std::cout << "    Duration      : "
                      << r.durationMinutes << " min  =>  "
                      << r.billableHours << " billable hour(s)\n";
            std::cout << "    Rate Used     : "
                      << r.rateUsed << " RWF/hr\n";
            std::cout << "    Fee Paid      : "
                      << r.totalFee << " RWF\n";
            printLine('-', 60);
        }
        std::cout << "\n";
    }

    void reportDailyRevenue() const {
        printLine('=', 60);
        std::cout << "  DAILY REVENUE REPORT\n";
        printLine('=', 60);
        if (history_.empty()) {
            std::cout << "  (No completed transactions to report)\n\n";
            return;
        }
        time_t now = time(NULL);
        struct tm* nowTm = localtime(&now);
        nowTm->tm_hour = 0; nowTm->tm_min = 0; nowTm->tm_sec = 0;
        time_t dayStart = mktime(nowTm);

        long long todayTotal    = 0, lifetimeTotal = 0;
        int todayCount = 0;
        long long todayByType[3] = {0, 0, 0};

        for (size_t i = 0; i < history_.size(); i++) {
            const CompletedRecord& r = history_[i];
            lifetimeTotal += r.totalFee;
            if (r.exitTime >= dayStart) {
                todayTotal += r.totalFee;
                todayCount++;
                if (r.vehicleType == MOTORCYCLE) todayByType[0] += r.totalFee;
                else if (r.vehicleType == CAR)   todayByType[1] += r.totalFee;
                else if (r.vehicleType == TRUCK)  todayByType[2] += r.totalFee;
            }
        }
        char dateBuf[12];
        strftime(dateBuf, sizeof(dateBuf), "%Y-%m-%d", localtime(&now));
        std::cout << "  Date         : " << dateBuf << "\n";
        std::cout << "  Transactions : " << todayCount << "\n";
        printLine('-', 60);
        std::cout << "  " << std::left << std::setw(20)
                  << "Motorcycle" << todayByType[0] << " RWF\n";
        std::cout << "  " << std::left << std::setw(20)
                  << "Car"        << todayByType[1] << " RWF\n";
        std::cout << "  " << std::left << std::setw(20)
                  << "Truck"      << todayByType[2] << " RWF\n";
        printLine('-', 60);
        std::cout << "  Today Total   : " << todayTotal    << " RWF\n";
        std::cout << "  Lifetime Total: " << lifetimeTotal << " RWF\n\n";
    }

    void showRates() const {
        printLine('-', 40);
        std::cout << "  Current Parking Rates (RWF per hour):\n";
        printLine('-', 40);
        std::map<VehicleType, long long>::const_iterator it;
        for (it = rates_.begin(); it != rates_.end(); ++it) {
            std::cout << "    " << std::left
                      << std::setw(14) << vehicleTypeToStr(it->first)
                      << ": " << it->second << " RWF/hr\n";
        }
        printLine('-', 40);
        std::cout << "\n";
    }

    /* Show which CSV files are in use */
    void showFileInfo() const {
        printLine('-', 60);
        std::cout << "  PERSISTENT CSV FILES\n";
        printLine('-', 60);
        std::cout << "  " << FILE_HISTORY
                  << "  -- all completed parking transactions\n";
        std::cout << "  " << FILE_SESSIONS
                  << " -- vehicles currently parked\n";
        std::cout << "  " << FILE_SLOTS
                  << "    -- all slot configurations\n";
        std::cout << "\n"
                  << "  These files are saved in the same folder as\n"
                  << "  the program and can be opened in Excel or any\n"
                  << "  spreadsheet application.\n";
        printLine('-', 60);
        std::cout << "\n";
    }

    long long currentRate(VehicleType vt) const {
        std::map<VehicleType, long long>::const_iterator it = rates_.find(vt);
        return (it != rates_.end()) ? it->second : 0;
    }

private:
    std::string findAvailableSlot(VehicleType vtype) const {
        std::map<VehicleType, std::vector<std::string> >::const_iterator
            ti = slotByType_.find(vtype);
        if (ti == slotByType_.end()) return "";
        const std::vector<std::string>& ids = ti->second;
        for (size_t i = 0; i < ids.size(); i++) {
            std::map<std::string, ParkingSlot>::const_iterator
                si = slots_.find(ids[i]);
            if (si != slots_.end() && si->second.status == AVAILABLE)
                return ids[i];
        }
        return "";
    }

    void printReceipt(const CompletedRecord& r) const {
        printLine('*', 54);
        std::cout << "         PARKING RECEIPT -- KIGALI CITY\n";
        printLine('*', 54);
        std::cout << "  Plate       : " << r.plate << "\n";
        std::cout << "  Type        : " << vehicleTypeToStr(r.vehicleType) << "\n";
        std::cout << "  Slot / Zone : " << r.slotId << " / " << r.zone << "\n";
        std::cout << "  Entry Time  : " << formatTime(r.entryTime) << "\n";
        std::cout << "  Exit Time   : " << formatTime(r.exitTime) << "\n";
        std::cout << "  Duration    : " << r.durationMinutes
                  << " min  =>  " << r.billableHours << " billable hour(s)\n";
        std::cout << "  Rate        : " << r.rateUsed << " RWF/hr\n";
        printLine('-', 54);
        std::cout << "  TOTAL FEE   : " << r.totalFee << " RWF\n";
        printLine('*', 54);
        std::cout << "\n";
    }

    std::map<std::string, ParkingSlot>               slots_;
    std::map<VehicleType, std::vector<std::string> > slotByType_;
    std::map<std::string, ActiveSession>             activeSessions_;
    std::vector<CompletedRecord>                     history_;
    std::map<VehicleType, long long>                 rates_;
};

/* =========================================================
   MENU HELPERS
   ========================================================= */

VehicleType promptVehicleType() {
    std::cout << "  Select vehicle type:\n";
    std::cout << "    1. Motorcycle\n";
    std::cout << "    2. Car\n";
    std::cout << "    3. Truck\n";
    int c = getMenuChoice(1, 3);
    if (c == 1) return MOTORCYCLE;
    if (c == 2) return CAR;
    return TRUCK;
}

/* Only seed demo slots if no slot file exists yet,
   so we don't duplicate on every restart */
void seedDemoSlotsIfNew(ParkingManager& mgr) {
    std::ifstream test(FILE_SLOTS);
    if (test.good()) return;           /* file exists -- already seeded */
    std::cout << "  No slot file found. Loading demo slots...\n";
    mgr.addSlot("A1",  CAR,        "Zone-A");
    mgr.addSlot("A2",  CAR,        "Zone-A");
    mgr.addSlot("B1",  MOTORCYCLE, "Zone-B");
    mgr.addSlot("B2",  MOTORCYCLE, "Zone-B");
    mgr.addSlot("C1",  TRUCK,      "Zone-C");
    std::cout << "\n";
}

/* =========================================================
   MAIN
   ========================================================= */

int main() {
    printLine('=', 54);
    std::cout << "   SMART PARKING MANAGEMENT SYSTEM\n";
    std::cout << "   Kigali City\n";
    printLine('=', 54);
    std::cout << "\n";

    ParkingManager mgr;

    std::cout << "  Loading saved data...\n";
    mgr.loadFromFiles();
    seedDemoSlotsIfNew(mgr);
    std::cout << "\n";

    bool running = true;
    while (running) {
        printLine('-', 54);
        std::cout << "  MAIN MENU\n";
        printLine('-', 54);
        std::cout << "  [Slot Management]\n";
        std::cout << "   1. Add a parking slot\n";
        std::cout << "   2. View all slots\n";
        std::cout << "   3. View available slots\n";
        std::cout << "  [Vehicle Operations]\n";
        std::cout << "   4. Vehicle entry\n";
        std::cout << "   5. Vehicle exit\n";
        std::cout << "   6. View parked vehicles\n";
        std::cout << "  [Pricing]\n";
        std::cout << "   7. View current rates\n";
        std::cout << "   8. Update parking rate\n";
        std::cout << "  [Reports]\n";
        std::cout << "   9. Vehicle history\n";
        std::cout << "  10. Daily revenue report\n";
        std::cout << "  [Files]\n";
        std::cout << "  11. Show CSV file locations\n";
        std::cout << "  [System]\n";
        std::cout << "   0. Exit system\n";
        printLine('-', 54);

        int choice = getMenuChoice(0, 11);

        switch (choice) {

            case 1: {
                std::cout << "\n  -- Add Parking Slot --\n";
                std::cout << "  Slot ID (e.g. A1, B203, P2-05, 101): ";
                std::string id;
                std::getline(std::cin, id);
                VehicleType vtype = promptVehicleType();
                std::cout << "  Zone (e.g. Zone-A, North Block, Level 3B): ";
                std::string zone;
                std::getline(std::cin, zone);
                mgr.addSlot(id, vtype, zone);
                break;
            }
            case 2:  mgr.reportAllSlots();        break;
            case 3:  mgr.reportAvailableSlots();  break;
            case 4: {
                std::cout << "\n  -- Vehicle Entry --\n";
                std::cout << "  Plate number (e.g. RAB123A): ";
                std::string plate;
                std::getline(std::cin, plate);
                VehicleType vtype = promptVehicleType();
                mgr.vehicleEntry(plate, vtype);
                break;
            }
            case 5: {
                std::cout << "\n  -- Vehicle Exit --\n";
                std::cout << "  Plate number: ";
                std::string plate;
                std::getline(std::cin, plate);
                mgr.vehicleExit(plate);
                break;
            }
            case 6:  mgr.reportParkedVehicles();  break;
            case 7:  mgr.showRates();             break;
            case 8: {
                std::cout << "\n  -- Update Parking Rate --\n";
                VehicleType vtype = promptVehicleType();
                long long newRate = getPositiveLong(
                    "  New rate in RWF/hr (e.g. 1500): ");
                mgr.updateRate(vtype, newRate);
                break;
            }
            case 9:  mgr.reportHistory();         break;
            case 10: mgr.reportDailyRevenue();    break;
            case 11: mgr.showFileInfo();          break;
            case 0:
                std::cout << "\n  All data has been saved to CSV files.\n";
                std::cout << "  System shut down. Goodbye.\n\n";
                running = false;
                break;
        }
    }

    return 0;
}
