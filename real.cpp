/*
 * ============================================================
 *  Smart Parking Management System -- Kigali City
 *  Compatible with: Dev C++ (MinGW), GCC, Clang, MSVC
 *  Standard: C++11 (no C++17 features used)
 *  Storage : In-memory only (no database)
 * ============================================================
 *
 * COMPATIBILITY FIXES for Dev C++ / MinGW:
 *  - No structured bindings (auto& [k,v]) -- uses iterators
 *  - No constexpr on non-literal types
 *  - No Unicode box-drawing chars -- plain ASCII borders
 *  - No std::to_string issues -- uses ostringstream
 *  - All headers are C++11 standard
 *
 * DATA STRUCTURE CHOICES (justified):
 *  slots_          -> std::map<string, ParkingSlot>
 *      O(log n) lookup by Slot ID; sorted iteration for reports.
 *
 *  activeSessions_ -> std::map<string, ActiveSession>
 *      Keyed by plate. O(log n) lookup on the entry/exit path.
 *      (unordered_map avoided: older MinGW can be unstable with it)
 *
 *  slotByType_     -> std::map<VehicleType, vector<string>>
 *      Secondary index so slot search only scans matching types.
 *
 *  history_        -> std::vector<CompletedRecord>
 *      Append-only log; sequential scan fine for reports.
 *
 *  rates_          -> std::map<VehicleType, long long>
 *      Fixed 3-entry table for hourly rates.
 *
 * OOP PRINCIPLES:
 *  Encapsulation  : all data private, accessed via methods
 *  Abstraction    : ParkingManager hides all DSA internals
 *  Inheritance    : VehicleBase -> Car / Motorcycle / Truck
 *  Polymorphism   : label() is virtual on VehicleBase
 * ============================================================
 */

#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

/* =========================================================
   UTILITY FUNCTIONS
   ========================================================= */

/* Convert any value to string safely (Dev C++ safe) */
template<typename T>
std::string toStr(T val) {
    std::ostringstream oss;
    oss << val;
    return oss.str();
}

/* Trim leading/trailing whitespace */
std::string trim(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

/* Convert string to uppercase */
std::string toUpper(std::string s) {
    for (size_t i = 0; i < s.size(); i++)
        s[i] = (char)toupper((unsigned char)s[i]);
    return s;
}

/* Slot ID: 1 to 10 chars.
   Accepted: digits only (1, 101, 205)
             OR alphanumeric+hyphens (A1, B203, P2-05, GF01)
   Rules: letters/digits/hyphens only; must contain at least
          one letter or digit; must not start/end with hyphen. */
bool isValidSlotId(const std::string& s) {
    if (s.empty() || s.size() > 10) return false;
    bool hasAlnum = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (isalnum((unsigned char)c)) { hasAlnum = true; continue; }
        if (c == '-') continue;
        return false;
    }
    if (s[0] == '-' || s[s.size() - 1] == '-') return false;
    return hasAlnum;
}

/* Zone: letters, digits, spaces, hyphens -- but must contain
   at least one letter (not digits-only).
   Valid  : Zone-A, North Block, P2, Level 3B, B-2, Gate 5
   Invalid: 123, 456, 99                                      */
bool isValidZone(const std::string& s) {
    if (s.empty()) return false;
    bool hasLetter = false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (isalpha((unsigned char)c))  { hasLetter = true; continue; }
        if (isdigit((unsigned char)c))  continue;
        if (c == ' ' || c == '-')       continue;
        return false;   /* Special chars not allowed */
    }
    return hasLetter;
}

/* Strip separators from a plate for normalization.
   "RAB 123 A", "KAB-123A", "RAB123A" all become "RAB123A" */
std::string stripPlate(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c != ' ' && c != '-') out += c;
    }
    return out;
}

/* Plate validation (applied AFTER stripping spaces/hyphens):
   - 2 to 12 characters when stripped
   - Only letters and digits (spaces/hyphens are separators, stripped first)
   - Must have at least one letter AND at least one digit
     (pure-letter or pure-digit plates are rejected as likely mistakes)
   Valid  : RAB123A, KAB-123A, "RAB 123 A", 1234ABC, T1
   Invalid: ABCDEFG (no digits), 123456 (no letters), !!!  */
bool isValidPlate(const std::string& stripped) {
    if (stripped.size() < 2 || stripped.size() > 12) return false;
    bool hasLetter = false, hasDigit = false;
    for (size_t i = 0; i < stripped.size(); i++) {
        if (isalpha((unsigned char)stripped[i])) { hasLetter = true; continue; }
        if (isdigit((unsigned char)stripped[i])) { hasDigit  = true; continue; }
        return false;   /* Any non-alnum char in stripped form = invalid */
    }
    return hasLetter && hasDigit;
}

/* Format time_t as "YYYY-MM-DD HH:MM:SS" */
std::string formatTime(time_t t) {
    struct tm* ti = localtime(&t);
    if (!ti) return "N/A";
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", ti);
    return std::string(buf);
}

/* Ceiling division: partial hour billed as full hour
   e.g. 65 min -> 2 hrs, 60 min -> 1 hr, 1 min -> 1 hr */
long long ceilHours(long long totalMinutes) {
    if (totalMinutes <= 0) return 1;
    return (totalMinutes + 59) / 60;
}

/* Safe integer menu input -- clears stream on bad input */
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
            std::cout << "  [!] Invalid input. Numbers only please.\n";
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
            std::cout << "  [!] Invalid input. Numbers only please.\n";
        }
    }
}

/* Print a separator line */
void printLine(char ch, int len) {
    for (int i = 0; i < len; i++) std::cout << ch;
    std::cout << "\n";
}


/* =========================================================
   ENUMS
   ========================================================= */

enum VehicleType { MOTORCYCLE = 0, CAR = 1, TRUCK = 2, UNKNOWN_TYPE = 3 };
enum SlotStatus  { AVAILABLE = 0, OCCUPIED = 1 };

/* Default hourly rates in RWF */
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

    ParkingSlot()
        : supportedType(UNKNOWN_TYPE), status(AVAILABLE) {}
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
   PARKING MANAGER -- core system
   ========================================================= */

class ParkingManager {
public:

    /* Constructor: set default rates */
    ParkingManager() {
        rates_[MOTORCYCLE] = DEFAULT_RATE_MOTORCYCLE;
        rates_[CAR]        = DEFAULT_RATE_CAR;
        rates_[TRUCK]      = DEFAULT_RATE_TRUCK;
    }

    /* -------------------------------------------------------
       TASK 1: Add a parking slot
       Slot ID: letters, digits, hyphens (e.g. A1, B203, P2-05)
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

        std::cout << "  [+] Slot " << id
                  << " | Type: " << vehicleTypeToStr(vtype)
                  << " | Zone: " << zone
                  << " | Status: Available\n";
        return true;
    }

    /* -------------------------------------------------------
       TASK 2: Vehicle entry
       Plate normalized to uppercase.
       Datetime recorded automatically from system clock.
       ------------------------------------------------------- */
    bool vehicleEntry(const std::string& rawPlate, VehicleType vtype) {
        /* Normalize: trim whitespace, strip hyphens/spaces, uppercase */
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
            std::cout << "  [!] No slots configured yet. "
                         "Please add slots first (Menu option 1).\n";
            return false;
        }
        /* A vehicle cannot be parked more than once at the same time */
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

        /* Mark slot occupied BEFORE creating session (no double-allocation) */
        slots_[slotId].status = OCCUPIED;

        time_t now = time(NULL);
        ActiveSession session;
        session.plate       = plate;
        session.vehicleType = vtype;
        session.slotId      = slotId;
        session.entryTime   = now;

        activeSessions_[plate] = session;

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
       Fee calculated at exit using CURRENT rate (not entry rate).
       Datetime recorded automatically from system clock.
       Completed record is frozen -- rate changes don't touch it.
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

        /* Guard: exit must be strictly after entry */
        if (exitTime <= entryTime) {
            std::cout << "  [!] Exit time is not after entry time. "
                         "Check system clock.\n";
            return false;
        }

        long long totalSeconds  = (long long)(exitTime - entryTime);
        long long totalMinutes  = (totalSeconds + 59) / 60; /* ceil to minutes */
        long long billableHours = ceilHours(totalMinutes);  /* ceil to hours   */

        /* Rate read NOW at exit -- current active price */
        long long rate    = currentRate(session.vehicleType);
        long long totalFee = billableHours * rate;

        /* Build completed record (fee frozen at this moment) */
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

        /* Release the slot */
        if (slots_.count(session.slotId))
            slots_[session.slotId].status = AVAILABLE;

        /* Erase session BEFORE adding to history */
        activeSessions_.erase(plate);

        /* Save to history */
        history_.push_back(rec);

        printReceipt(rec);
        return true;
    }

    /* -------------------------------------------------------
       TASK 3: Update parking rate
       Future exits use new rate. History records unchanged.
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
            for (it = activeSessions_.begin();
                 it != activeSessions_.end(); ++it) {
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

        /* Find start of today (midnight local time) */
        time_t now = time(NULL);
        struct tm* nowTm = localtime(&now);
        nowTm->tm_hour = 0;
        nowTm->tm_min  = 0;
        nowTm->tm_sec  = 0;
        time_t dayStart = mktime(nowTm);

        long long todayTotal    = 0;
        long long lifetimeTotal = 0;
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

        /* Get today's date string */
        char dateBuf[12];
        strftime(dateBuf, sizeof(dateBuf), "%Y-%m-%d", localtime(&now));

        std::cout << "  Date        : " << dateBuf << "\n";
        std::cout << "  Transactions: " << todayCount << "\n";
        printLine('-', 60);
        std::cout << std::left
                  << "  " << std::setw(20) << "Motorcycle"
                  << todayByType[0] << " RWF\n";
        std::cout << "  " << std::setw(20) << "Car"
                  << todayByType[1] << " RWF\n";
        std::cout << "  " << std::setw(20) << "Truck"
                  << todayByType[2] << " RWF\n";
        printLine('-', 60);
        std::cout << "  Today Total  : " << todayTotal << " RWF\n";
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

    long long currentRate(VehicleType vt) const {
        std::map<VehicleType, long long>::const_iterator it = rates_.find(vt);
        return (it != rates_.end()) ? it->second : 0;
    }

private:

    /* Find first available slot matching the vehicle type
       O(k) -- only scans slots of matching type */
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
                  << " min  =>  " << r.billableHours
                  << " billable hour(s)\n";
        std::cout << "  Rate        : " << r.rateUsed << " RWF/hr\n";
        printLine('-', 54);
        std::cout << "  TOTAL FEE   : " << r.totalFee << " RWF\n";
        printLine('*', 54);
        std::cout << "\n";
    }

    /* Data members */
    std::map<std::string, ParkingSlot>              slots_;
    std::map<VehicleType, std::vector<std::string> > slotByType_;
    std::map<std::string, ActiveSession>            activeSessions_;
    std::vector<CompletedRecord>                    history_;
    std::map<VehicleType, long long>                rates_;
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

void seedDemoSlots(ParkingManager& mgr) {
    std::cout << "  Loading demo slots...\n";
    mgr.addSlot("A1",   CAR,        "Zone-A");
    mgr.addSlot("A2",   CAR,        "Zone-A");
    mgr.addSlot("B1",   MOTORCYCLE, "Zone-B");
    mgr.addSlot("B2",   MOTORCYCLE, "Zone-B");
    mgr.addSlot("C1",   TRUCK,      "Zone-C");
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
    seedDemoSlots(mgr);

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
        std::cout << "  [System]\n";
        std::cout << "   0. Exit system\n";
        printLine('-', 54);

        int choice = getMenuChoice(0, 10);

        switch (choice) {

            /* --- Add slot ---------------------------------- */
            case 1: {
                std::cout << "\n  -- Add Parking Slot --\n";
                std::cout << "  Slot ID (letters/digits/hyphens, e.g. A1, B203, P2-05): ";
                std::string id;
                std::getline(std::cin, id);

                VehicleType vtype = promptVehicleType();

                std::cout << "  Zone (letters/spaces/hyphens, e.g. Zone-A): ";
                std::string zone;
                std::getline(std::cin, zone);

                mgr.addSlot(id, vtype, zone);
                break;
            }

            /* --- All slots --------------------------------- */
            case 2:
                mgr.reportAllSlots();
                break;

            /* --- Available slots --------------------------- */
            case 3:
                mgr.reportAvailableSlots();
                break;

            /* --- Vehicle entry ----------------------------- */
            case 4: {
                std::cout << "\n  -- Vehicle Entry --\n";
                std::cout << "  Plate number (e.g. RAB123A): ";
                std::string plate;
                std::getline(std::cin, plate);

                VehicleType vtype = promptVehicleType();
                mgr.vehicleEntry(plate, vtype);
                break;
            }

            /* --- Vehicle exit ------------------------------ */
            case 5: {
                std::cout << "\n  -- Vehicle Exit --\n";
                std::cout << "  Plate number: ";
                std::string plate;
                std::getline(std::cin, plate);
                mgr.vehicleExit(plate);
                break;
            }

            /* --- Parked vehicles --------------------------- */
            case 6:
                mgr.reportParkedVehicles();
                break;

            /* --- View rates -------------------------------- */
            case 7:
                mgr.showRates();
                break;

            /* --- Update rate ------------------------------- */
            case 8: {
                std::cout << "\n  -- Update Parking Rate --\n";
                VehicleType vtype = promptVehicleType();
                long long newRate = getPositiveLong(
                    "  New rate in RWF/hr (e.g. 1500): ");
                mgr.updateRate(vtype, newRate);
                break;
            }

            /* --- History ----------------------------------- */
            case 9:
                mgr.reportHistory();
                break;

            /* --- Revenue ----------------------------------- */
            case 10:
                mgr.reportDailyRevenue();
                break;

            /* --- Exit -------------------------------------- */
            case 0:
                std::cout << "\n  System shut down. Goodbye.\n\n";
                running = false;
                break;
        }
    }

    return 0;
}
