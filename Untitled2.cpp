#include <iostream>
#include <unordered_map>
#include <vector>
#include <iomanip>
#include <cmath>

using namespace std;

// ---------------- ENUM ----------------
enum VehicleType { MOTORCYCLE, CAR, TRUCK };
enum SlotStatus { AVAILABLE, OCCUPIED };

// ---------------- HELPERS ----------------
string toString(VehicleType type) {
    if (type == MOTORCYCLE) return "Motorcycle";
    if (type == CAR) return "Car";
    return "Truck";
}

VehicleType parseVehicleType(string type) {
    if (type == "Motorcycle") return MOTORCYCLE;
    if (type == "Car") return CAR;
    if (type == "Truck") return TRUCK;
    throw invalid_argument("Invalid vehicle type");
}

// ---------------- SLOT ----------------
class Slot {
public:
    string slotId;
    VehicleType type;
    string zone;
    SlotStatus status;

    Slot() {}

    Slot(string id, VehicleType t, string z)
        : slotId(id), type(t), zone(z), status(AVAILABLE) {}
};

// ---------------- VEHICLE RECORD ----------------
class VehicleRecord {
public:
    string plate;
    VehicleType type;
    int entryTime;
    string slotId;
    bool active;

    VehicleRecord() {}

    VehicleRecord(string p, VehicleType t, int e, string s)
        : plate(p), type(t), entryTime(e), slotId(s), active(true) {}
};

// ---------------- TRANSACTION ----------------
class Transaction {
public:
    string plate;
    string slotId;
    VehicleType type;
    int duration;
    int fee;

    Transaction(string p, string s, VehicleType t, int d, int f)
        : plate(p), slotId(s), type(t), duration(d), fee(f) {}
};

// ---------------- PARKING SYSTEM ----------------
class ParkingSystem {
private:
    unordered_map<string, Slot> slots;
    unordered_map<string, VehicleRecord> activeVehicles;
    vector<Transaction> history;

    unordered_map<int, int> pricePerHour;

public:
    ParkingSystem() {
        pricePerHour[MOTORCYCLE] = 500;
        pricePerHour[CAR] = 1000;
        pricePerHour[TRUCK] = 1500;
    }

    // -------- VALIDATION --------
    bool validPlate(const string &plate) {
        if (plate.empty()) return false;
        for (char c : plate) {
            if (!isalnum(c) && c != '-') return false;
        }
        return true;
    }

    // -------- SLOT CONFIG --------
    void addSlot(string id, string zone, VehicleType type) {
        if (id.empty()) {
            cout << "Slot ID cannot be empty.\n";
            return;
        }
        if (slots.count(id)) {
            cout << "Slot already exists.\n";
            return;
        }

        slots[id] = Slot(id, type, zone);
        cout << "Slot added successfully.\n";
    }

    // -------- FIND SLOT --------
    Slot* findAvailableSlot(VehicleType type) {
        for (auto &pair : slots) {
            Slot &slot = pair.second;
            if (slot.type == type && slot.status == AVAILABLE) {
                return &slot;
            }
        }
        return nullptr;
    }

    // -------- VEHICLE ENTRY --------
    void vehicleEntry(string plate, VehicleType type, int entryTime) {
        if (!validPlate(plate)) {
            cout << "Invalid plate format.\n";
            return;
        }

        if (activeVehicles.count(plate)) {
            cout << "Vehicle already parked.\n";
            return;
        }

        Slot* slot = findAvailableSlot(type);
        if (!slot) {
            cout << "No available slot for this vehicle type.\n";
            return;
        }

        slot->status = OCCUPIED;
        activeVehicles[plate] = VehicleRecord(plate, type, entryTime, slot->slotId);

        cout << "Vehicle parked at slot: " << slot->slotId << "\n";
    }

    // -------- EXIT --------
    void vehicleExit(string plate, int exitTime) {
        if (!activeVehicles.count(plate)) {
            cout << "Vehicle not found.\n";
            return;
        }

        VehicleRecord vr = activeVehicles[plate];
        int duration = exitTime - vr.entryTime;

        if (duration <= 0) {
            cout << "Invalid exit time.\n";
            return;
        }

        int hours = ceil(duration / 60.0);
        int fee = hours * pricePerHour[vr.type];

        slots[vr.slotId].status = AVAILABLE;

        history.push_back(Transaction(plate, vr.slotId, vr.type, hours, fee));

        activeVehicles.erase(plate);

        cout << "Vehicle exited.\n";
        cout << "Duration: " << hours << " hour(s)\n";
        cout << "Fee: " << fee << " RWF\n";
    }

    // -------- PRICE UPDATE --------
    void updatePrice(VehicleType type, int price) {
        if (price <= 0) {
            cout << "Invalid price.\n";
            return;
        }

        pricePerHour[type] = price;
        cout << "Price updated successfully.\n";
    }

    // -------- REPORTS --------
    void showAvailableSlots() {
        cout << "\nAvailable Slots:\n";
        for (auto &p : slots) {
            if (p.second.status == AVAILABLE) {
                cout << p.second.slotId << " (" << toString(p.second.type) << ")\n";
            }
        }
    }

    void showActiveVehicles() {
        cout << "\nParked Vehicles:\n";
        for (auto &p : activeVehicles) {
            cout << p.first << " -> Slot " << p.second.slotId << "\n";
        }
    }

    void showHistory() {
        cout << "\nTransaction History:\n";
        for (auto &t : history) {
            cout << t.plate << " | " << t.slotId
                 << " | " << t.duration << "h | " << t.fee << " RWF\n";
        }
    }
};

// ---------------- MENU ----------------
int main() {
    ParkingSystem system;
    int choice;

    do {
        cout << "\n===== SMART PARKING SYSTEM =====\n";
        cout << "1. Add Parking Slot\n";
        cout << "2. Vehicle Entry\n";
        cout << "3. Vehicle Exit\n";
        cout << "4. Update Price\n";
        cout << "5. Show Available Slots\n";
        cout << "6. Show Parked Vehicles\n";
        cout << "7. Show History\n";
        cout << "0. Exit\n";
        cout << "Enter choice: ";
        cin >> choice;

        try {
            if (choice == 1) {
                string id, zone, type;
                cout << "Slot ID: "; cin >> id;
                cout << "Zone: "; cin >> zone;
                cout << "Type (Motorcycle/Car/Truck): "; cin >> type;

                system.addSlot(id, zone, parseVehicleType(type));
            }
            else if (choice == 2) {
                string plate, type;
                int time;
                cout << "Plate: "; cin >> plate;
                cout << "Type: "; cin >> type;
                cout << "Entry time (minutes): "; cin >> time;

                system.vehicleEntry(plate, parseVehicleType(type), time);
            }
            else if (choice == 3) {
                string plate;
                int time;
                cout << "Plate: "; cin >> plate;
                cout << "Exit time (minutes): "; cin >> time;

                system.vehicleExit(plate, time);
            }
            else if (choice == 4) {
                string type;
                int price;
                cout << "Type: "; cin >> type;
                cout << "New price: "; cin >> price;

                system.updatePrice(parseVehicleType(type), price);
            }
            else if (choice == 5) system.showAvailableSlots();
            else if (choice == 6) system.showActiveVehicles();
            else if (choice == 7) system.showHistory();
        }
        catch (exception &e) {
            cout << "Error: " << e.what() << "\n";
        }

    } while (choice != 0);

    return 0;
}
