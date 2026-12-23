#include "Menu.h"
#include "PmisLeafActions.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include "sqlite3mc_amalgamation.h" // Provided by sqlite3multipleciphers
#include <stdexcept>
#include <string>
#include <vector>

// ============================================================================
// 1. ADMIN MENU
// ============================================================================
class AdminMenu : public Menu {
protected:
    bool entryCheckMethod() override {
        auto session = pmis::get_current_session();
        if (!session || session->role != pmis::UserRole::Admin) {
            std::cout << "\n[Access Denied] Valid Admin session required.\n";
            pmis::logout_session();
            abortMenu();
            return false;
        }
        std::cout << "\nWelcome to the Admin Dashboard, " << session->username << "!\n";
        return true;
    }

    void exitMethod() override {
        auto session = pmis::get_current_session();
        if (session) {
            std::cout << "\nLogging out Admin user: " << session->username << "...\n";
        }
        pmis::logout_session();
    }

public:
    AdminMenu(std::string exitOptionName, std::string exitOptionHelpMessage)
        : Menu(exitOptionName, exitOptionHelpMessage) {
        this->currentNode = new Node("Patient Medical IS - Admin Dashboard",
            std::vector<Node*>{
                new Node("User & Account Management", "Create, link, activate/deactivate users and reset passwords.", std::vector<Node*>{
                    new Node("Create New System User", pmis::admin_create_user, "Create a new Admin, Receptionist, or Therapist user login."),
                    new Node("Link Therapist Profile to User Login", pmis::admin_link_therapist_to_user, "Bind an unlinked therapist user account to a clinical therapist profile."),
                    new Node("View All User Accounts", pmis::admin_view_all_users, "List all system user accounts, roles, active status, and linked therapists."),
                    new Node("Toggle User Active Status", pmis::admin_toggle_user_active, "Activate or deactivate an existing user account."),
                    new Node("Reset User Password", pmis::admin_reset_user_password, "Overwrite the password for a user account.")
                }),
                new Node("Therapist Roster Management", "Manage clinical therapist profiles and availability status.", std::vector<Node*>{
                    new Node("Register New Therapist Profile", pmis::admin_register_therapist, "Create a new physical therapist profile with license and specialization."),
                    new Node("View / Edit Therapist Profile", pmis::admin_edit_therapist, "View all therapists and update specialization, license, or phone."),
                    new Node("Toggle Therapist Active Status", pmis::admin_toggle_therapist_active, "Activate or deactivate a therapist profile.")
                }),
                new Node("Financial Oversight & Audit Reports", "Read-only revenue reports, CBE FT audits, and balance tracking.", std::vector<Node*>{
                    new Node("Clinic Revenue Summary", pmis::admin_report_revenue_summary, "View gross invoiced, voids, cash vs CBE collections, and refunds by date range."),
                    new Node("CBE Bank Reference Audit", pmis::admin_audit_cbe_reference, "Look up CBE bank transactions by FT reference code."),
                    new Node("Voids & Refunds Audit Trail", pmis::admin_audit_voids_and_refunds, "Audit all voided invoices and issued refunds with staff attribution."),
                    new Node("Outstanding Patient Balances", pmis::admin_report_outstanding_balances, "View all patients with unpaid net balances.")
                })
            }
        );
    }
};

// ============================================================================
// 2. RECEPTIONIST MENU
// ============================================================================
class ReceptionistMenu : public Menu {
protected:
    bool entryCheckMethod() override {
        auto session = pmis::get_current_session();
        if (!session || session->role != pmis::UserRole::Receptionist) {
            std::cout << "\n[Access Denied] Valid Receptionist session required.\n";
            pmis::logout_session();
            abortMenu();
            return false;
        }
        std::cout << "\nWelcome to the Receptionist Dashboard, " << session->username << "!\n";
        return true;
    }

    void exitMethod() override {
        auto session = pmis::get_current_session();
        if (session) {
            std::cout << "\nLogging out Receptionist: " << session->username << "...\n";
        }
        pmis::logout_session();
    }

public:
    ReceptionistMenu(std::string exitOptionName, std::string exitOptionHelpMessage)
        : Menu(exitOptionName, exitOptionHelpMessage) {
        this->currentNode = new Node("Patient Medical IS - Receptionist Dashboard",
            std::vector<Node*>{
                new Node("Patient Management", "Register patients and maintain demographics and baseline medical histories.", std::vector<Node*>{
                    new Node("Register New Patient", pmis::reception_register_patient, "Register a new patient and optionally record baseline medical history."),
                    new Node("View / Edit Demographics & Emergency Contact", pmis::reception_edit_patient_demographics, "Search a patient and update contact or emergency contact details."),
                    new Node("View / Update Baseline Medical History", pmis::reception_update_medical_history, "View or update chronic conditions, allergies, medications, and contraindications.")
                }),
                new Node("Schedule & Appointment Management", "Manage recurring weekly slots, generate appointments, and book walk-ins.", std::vector<Node*>{
                    new Node("Create Recurring Weekly Schedule", pmis::reception_create_recurring_schedule, "Assign a patient to a recurring weekly time slot with a therapist."),
                    new Node("View / Deactivate Recurring Schedules", pmis::reception_deactivate_recurring_schedule, "View active weekly schedules and deactivate finished schedules."),
                    new Node("Generate Appointments from Recurring Schedule", pmis::reception_generate_appointments_from_schedule, "Generate date-specific appointments across a date range from an active schedule."),
                    new Node("Book Ad-Hoc / Walk-In Appointment", pmis::reception_book_adhoc_appointment, "Book a one-off appointment without a recurring schedule."),
                    new Node("View Daily Clinic Schedule", pmis::reception_view_daily_clinic_schedule, "View all scheduled and ad-hoc clinic appointments for a given date."),
                    new Node("Update Appointment Status / Time", pmis::reception_update_appointment_status_or_time, "Mark an appointment cancelled/no-show or reschedule its date and time.")
                }),
                new Node("Billing & Transactions Ledger", "Manage invoices, cash/CBE payments, voids, and refunds.", std::vector<Node*>{
                    new Node("View Full Patient Transaction History", pmis::reception_view_patient_transaction_history, "Inspect a patient's complete ledger and current net balance due."),
                    new Node("Issue New Invoice", pmis::reception_issue_invoice, "Create a new invoice for a patient (optionally linked to an appointment)."),
                    new Node("Record Payment (Cash or CBE Bank)", pmis::reception_record_payment, "Record a Cash or CBE Bank payment (with FT reference) against an open invoice."),
                    new Node("Void an Unpaid Invoice", pmis::reception_void_unpaid_invoice, "Void an invoice that has zero payments recorded against it."),
                    new Node("Issue Refund Against a Payment", pmis::reception_issue_refund, "Issue a Cash or CBE Bank refund against an existing payment.")
                })
            }
        );
    }
};

// ============================================================================
// 3. THERAPIST MENU
// ============================================================================
// ============================================================================
// 3. THERAPIST MENU
// ============================================================================
class TherapistMenu : public Menu {
protected:
    bool entryCheckMethod() override {
        auto session = pmis::get_current_session();
        if (!session || session->role != pmis::UserRole::Therapist || !session->therapist_id) {
            std::cout << "\n[Access Denied] Valid Therapist session with linked clinical profile required.\n";
            pmis::logout_session();
            abortMenu();
            return false;
        }
        std::cout << "\nWelcome to the Therapist Dashboard, " << session->username << "!\n";
        return true;
    }

    void exitMethod() override {
        auto session = pmis::get_current_session();
        if (session) {
            std::cout << "\nLogging out Therapist: " << session->username << "...\n";
        }
        pmis::logout_session();
    }

public:
    TherapistMenu(std::string exitOptionName, std::string exitOptionHelpMessage)
        : Menu(exitOptionName, exitOptionHelpMessage) {
        this->currentNode = new Node("Patient Medical IS - Therapist Dashboard",
            std::vector<Node*>{
                new Node("My Schedule & Appointments", "View your daily appointments, date-range schedule, and weekly patient slots.", std::vector<Node*>{
                    new Node("Today's Appointments", pmis::therapist_view_todays_appointments, "List all appointments assigned to you for today."),
                    new Node("Upcoming / Past Appointments by Date Range", pmis::therapist_view_appointments_by_date_range, "View your appointments within a specified start and end date."),
                    new Node("My Recurring Weekly Patient Slots", pmis::therapist_view_recurring_schedule_slots, "View your active weekly recurring patient schedule blocks.")
                }),
                new Node("My Assigned Patients", "Inspect demographics, medical history, assessments, and logs for your patients.", std::vector<Node*>{
                    new Node("View Demographics & Full Medical History", pmis::therapist_view_patient_demographics_and_history, "View read-only demographics, contraindications, and allergies for an assigned patient."),
                    new Node("View Initial Assessments History", pmis::therapist_view_patient_initial_assessments, "View all initial intake evaluations and rehab goals for an assigned patient."),
                    new Node("View Chronological Treatment Logs", pmis::therapist_view_patient_treatment_logs, "View session-by-session treatment notes and pain score progress.")
                }),
                new Node("Clinical Documentation", "Record initial evaluations and complete sessions with treatment logs.", std::vector<Node*>{
                    new Node("Record Initial Assessment", pmis::therapist_record_initial_assessment, "Create a new clinical intake assessment and rehabilitation plan."),
                    new Node("Complete Appointment & Log Session", pmis::therapist_complete_appointment_and_log_treatment, "Log session exercises/notes and mark the appointment as completed."),
                    new Node("View My Recent Treatment Logs", pmis::therapist_view_recent_treatment_logs, "List your 20 most recently recorded session treatment logs.")
                })
            }
        );
    }
};



// ============================================================================
// 4. DATABASE SCHEMA INITIALIZATION, SEEDING & ENCRYPTED CONNECTION
// ============================================================================
namespace {
void exec_or_throw(sqlite3* db, const char* sql, const char* context) {
char* err = nullptr;
if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
std::string msg = err ? err : "SQLite execution error";
sqlite3_free(err);
throw std::runtime_error(std::string(context) + ": " + msg);
}
}
void initialize_database_schema(sqlite3* db) {
static const char* kSchemaSql = R"SQL(
CREATE TABLE users (
user_id INTEGER PRIMARY KEY AUTOINCREMENT,
username TEXT NOT NULL UNIQUE,
password_hash TEXT NOT NULL,
role TEXT NOT NULL CHECK (role IN ('admin', 'receptionist', 'therapist')),
is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
created_at TEXT NOT NULL DEFAULT (datetime('now'))
);
CREATE TABLE therapists (
therapist_id INTEGER PRIMARY KEY AUTOINCREMENT,
user_id INTEGER UNIQUE,
first_name TEXT NOT NULL,
last_name TEXT NOT NULL,
specialization TEXT NOT NULL,
license_number TEXT NOT NULL UNIQUE,
phone TEXT NOT NULL,
is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
FOREIGN KEY (user_id) REFERENCES users(user_id) ON DELETE SET NULL
);
CREATE TABLE patients (
patient_id INTEGER PRIMARY KEY AUTOINCREMENT,
first_name TEXT NOT NULL,
last_name TEXT NOT NULL,
date_of_birth TEXT NOT NULL,
gender TEXT NOT NULL CHECK (gender IN ('M', 'F', 'Other')),
phone TEXT NOT NULL,
address TEXT,
emergency_contact_name TEXT NOT NULL,
emergency_contact_phone TEXT NOT NULL,
registered_at TEXT NOT NULL DEFAULT (datetime('now'))
);
CREATE TABLE medical_histories (
history_id INTEGER PRIMARY KEY AUTOINCREMENT,
patient_id INTEGER NOT NULL UNIQUE,
chronic_conditions TEXT,
allergies TEXT,
current_medications TEXT,
past_surgeries TEXT,
contraindications TEXT,
updated_at TEXT NOT NULL DEFAULT (datetime('now')),
FOREIGN KEY (patient_id) REFERENCES patients(patient_id) ON DELETE CASCADE
);
CREATE TABLE initial_assessments (
assessment_id INTEGER PRIMARY KEY AUTOINCREMENT,
patient_id INTEGER NOT NULL,
therapist_id INTEGER NOT NULL,
chief_complaint TEXT NOT NULL,
clinical_diagnosis TEXT NOT NULL,
baseline_pain_score INTEGER NOT NULL CHECK (baseline_pain_score BETWEEN 0 AND 10),
mobility_findings TEXT NOT NULL,
rehab_goals TEXT NOT NULL,
recommended_sessions INTEGER CHECK (recommended_sessions > 0),
assessed_at TEXT NOT NULL DEFAULT (datetime('now')),
FOREIGN KEY (patient_id) REFERENCES patients(patient_id) ON DELETE RESTRICT,
FOREIGN KEY (therapist_id) REFERENCES therapists(therapist_id) ON DELETE RESTRICT
);
CREATE TABLE schedule (
schedule_id INTEGER PRIMARY KEY AUTOINCREMENT,
patient_id INTEGER NOT NULL,
therapist_id INTEGER NOT NULL,
day_of_week INTEGER NOT NULL CHECK (day_of_week BETWEEN 0 AND 6),
start_time TEXT NOT NULL,
end_time TEXT NOT NULL,
effective_from TEXT NOT NULL,
effective_until TEXT,
is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
created_by INTEGER NOT NULL,
created_at TEXT NOT NULL DEFAULT (datetime('now')),
CHECK (start_time < end_time),
CHECK (effective_until IS NULL OR effective_from <= effective_until),
FOREIGN KEY (patient_id) REFERENCES patients(patient_id) ON DELETE RESTRICT,
FOREIGN KEY (therapist_id) REFERENCES therapists(therapist_id) ON DELETE RESTRICT,
FOREIGN KEY (created_by) REFERENCES users(user_id) ON DELETE RESTRICT
);
CREATE TABLE appointments (
appointment_id INTEGER PRIMARY KEY AUTOINCREMENT,
schedule_id INTEGER,
patient_id INTEGER NOT NULL,
therapist_id INTEGER NOT NULL,
appointment_date TEXT NOT NULL,
start_time TEXT NOT NULL,
end_time TEXT NOT NULL,
status TEXT NOT NULL DEFAULT 'scheduled'
CHECK (status IN ('scheduled', 'completed', 'cancelled', 'no_show')),
notes TEXT,
created_by INTEGER NOT NULL,
created_at TEXT NOT NULL DEFAULT (datetime('now')),
CHECK (start_time < end_time),
FOREIGN KEY (schedule_id) REFERENCES schedule(schedule_id) ON DELETE SET NULL,
FOREIGN KEY (patient_id) REFERENCES patients(patient_id) ON DELETE RESTRICT,
FOREIGN KEY (therapist_id) REFERENCES therapists(therapist_id) ON DELETE RESTRICT,
FOREIGN KEY (created_by) REFERENCES users(user_id) ON DELETE RESTRICT
);
CREATE TABLE treatment_logs (
log_id INTEGER PRIMARY KEY AUTOINCREMENT,
appointment_id INTEGER NOT NULL UNIQUE,
assessment_id INTEGER NOT NULL,
therapist_id INTEGER NOT NULL,
subjective_notes TEXT NOT NULL,
exercises_performed TEXT NOT NULL,
pain_score_before INTEGER CHECK (pain_score_before BETWEEN 0 AND 10),
pain_score_after INTEGER CHECK (pain_score_after BETWEEN 0 AND 10),
progress_summary TEXT NOT NULL,
logged_at TEXT NOT NULL DEFAULT (datetime('now')),
FOREIGN KEY (appointment_id) REFERENCES appointments(appointment_id) ON DELETE RESTRICT,
FOREIGN KEY (assessment_id) REFERENCES initial_assessments(assessment_id) ON DELETE RESTRICT,
FOREIGN KEY (therapist_id) REFERENCES therapists(therapist_id) ON DELETE RESTRICT
);
CREATE TABLE transactions (
transaction_id INTEGER PRIMARY KEY AUTOINCREMENT,
patient_id INTEGER NOT NULL,
appointment_id INTEGER,
reference_transaction_id INTEGER,
transaction_type TEXT NOT NULL
CHECK (transaction_type IN ('invoice', 'void', 'payment', 'refund')),
amount_cents INTEGER NOT NULL CHECK (amount_cents > 0),
payment_method TEXT
CHECK (payment_method IN ('cash', 'cbe_bank')),
reference_code TEXT,
notes TEXT,
recorded_by INTEGER NOT NULL,
transaction_date TEXT NOT NULL DEFAULT (datetime('now')),
CHECK (
(transaction_type = 'invoice' AND reference_transaction_id IS NULL) OR
(transaction_type IN ('void', 'payment', 'refund') AND reference_transaction_id IS NOT NULL)
),
CHECK (
(transaction_type IN ('invoice', 'void') AND payment_method IS NULL) OR
(transaction_type IN ('payment', 'refund') AND payment_method IN ('cash', 'cbe_bank'))
),
CHECK (
payment_method != 'cbe_bank' OR
(reference_code IS NOT NULL AND length(trim(reference_code)) > 0)
),
FOREIGN KEY (patient_id) REFERENCES patients(patient_id) ON DELETE RESTRICT,
FOREIGN KEY (appointment_id) REFERENCES appointments(appointment_id) ON DELETE RESTRICT,
FOREIGN KEY (reference_transaction_id) REFERENCES transactions(transaction_id) ON DELETE RESTRICT,
FOREIGN KEY (recorded_by) REFERENCES users(user_id) ON DELETE RESTRICT
);
CREATE INDEX idx_patients_name ON patients(last_name, first_name);
CREATE INDEX idx_schedule_therapist ON schedule(therapist_id, day_of_week, is_active);
CREATE INDEX idx_schedule_patient ON schedule(patient_id, is_active);
CREATE UNIQUE INDEX idx_appointments_unique_scheduled_slot
ON appointments(schedule_id, appointment_date)
WHERE schedule_id IS NOT NULL;
CREATE INDEX idx_appointments_date ON appointments(appointment_date, therapist_id);
CREATE INDEX idx_appointments_patient ON appointments(patient_id);
CREATE INDEX idx_transactions_patient ON transactions(patient_id);
CREATE INDEX idx_transactions_ref ON transactions(reference_transaction_id);
CREATE UNIQUE INDEX idx_transactions_cbe_ref
ON transactions(reference_code)
WHERE payment_method = 'cbe_bank' AND reference_code IS NOT NULL;
CREATE TRIGGER trg_validate_appointment_schedule_match_insert
BEFORE INSERT ON appointments
WHEN NEW.schedule_id IS NOT NULL
BEGIN
SELECT RAISE(ABORT, 'Appointment patient_id or therapist_id does not match the linked schedule')
WHERE NOT EXISTS (
SELECT 1 FROM schedule
WHERE schedule_id = NEW.schedule_id
AND patient_id = NEW.patient_id
AND therapist_id = NEW.therapist_id
);
END;
CREATE TRIGGER trg_validate_appointment_schedule_match_update
BEFORE UPDATE OF schedule_id, patient_id, therapist_id ON appointments
WHEN NEW.schedule_id IS NOT NULL
BEGIN
SELECT RAISE(ABORT, 'Appointment patient_id or therapist_id does not match the linked schedule')
WHERE NOT EXISTS (
SELECT 1 FROM schedule
WHERE schedule_id = NEW.schedule_id
AND patient_id = NEW.patient_id
AND therapist_id = NEW.therapist_id
);
END;
CREATE TRIGGER trg_validate_transaction_reference
BEFORE INSERT ON transactions
WHEN NEW.reference_transaction_id IS NOT NULL
BEGIN
SELECT RAISE(ABORT, 'Void and payment transactions must reference an invoice for the same patient')
WHERE NEW.transaction_type IN ('void', 'payment')
AND NOT EXISTS (
SELECT 1 FROM transactions
WHERE transaction_id = NEW.reference_transaction_id
AND transaction_type = 'invoice'
AND patient_id = NEW.patient_id
);
SELECT RAISE(ABORT, 'Refund transactions must reference a payment for the same patient')
WHERE NEW.transaction_type = 'refund'
AND NOT EXISTS (
SELECT 1 FROM transactions
WHERE transaction_id = NEW.reference_transaction_id
AND transaction_type = 'payment'
AND patient_id = NEW.patient_id
);
END;
)SQL";
exec_or_throw(db, kSchemaSql, "initialize_database_schema");
}

void seed_default_users(sqlite3* db) {
    exec_or_throw(
        db,
        "INSERT OR IGNORE INTO users (username, password_hash, role, is_active) "
        "VALUES ('admin', 'admin1234', 'admin', 1);",
        "seed admin"
    );

    exec_or_throw(
        db,
        "INSERT OR IGNORE INTO users (username, password_hash, role, is_active) "
        "VALUES ('reception', 'recep1234', 'receptionist', 1);",
        "seed receptionist"
    );

    exec_or_throw(
        db,
        "INSERT OR IGNORE INTO users (username, password_hash, role, is_active) "
        "VALUES ('therapist', 'therapist1234', 'therapist', 1);",
        "seed therapist user"
    );

    exec_or_throw(
        db,
        "INSERT OR IGNORE INTO therapists "
        "  (user_id, first_name, last_name, specialization, license_number, phone, is_active) "
        "SELECT user_id, 'Dawit', 'Bekele', 'Orthopedic & Sports Physical Therapy', 'PT-ET-1001', '+251911000001', 1 "
        "FROM users WHERE username = 'therapist' "
        "  AND NOT EXISTS (SELECT 1 FROM therapists WHERE license_number = 'PT-ET-1001');",
        "seed therapist profile"
    );
}

sqlite3* open_encrypted_database(const std::string& db_path, const std::string& passphrase) {
namespace fs = std::filesystem;
std::error_code ec;
const bool is_new_db = !fs::exists(db_path, ec) || fs::file_size(db_path, ec) == 0;
sqlite3* db = nullptr;
if (sqlite3_open(db_path.c_str(), &db) != SQLITE_OK) {
std::cerr << "[DB Error] Unable to open database file: " << sqlite3_errmsg(db) << "\n";
if (db) sqlite3_close(db);
return nullptr;
}
char* err_msg = nullptr;
// 1. Select SQLite3MultipleCiphers encryption algorithm (ChaCha20-Poly1305)
if (sqlite3_exec(db, "PRAGMA cipher = 'chacha20';", nullptr, nullptr, &err_msg) != SQLITE_OK) {
std::cerr << "[Crypto Error] Failed to set cipher: " << (err_msg ? err_msg : "") << "\n";
sqlite3_free(err_msg);
sqlite3_close(db);
return nullptr;
}
// 2. Apply encryption passphrase
if (sqlite3_key(db, passphrase.data(), static_cast<int>(passphrase.size())) != SQLITE_OK) {
std::cerr << "[Crypto Error] sqlite3_key failed: " << sqlite3_errmsg(db) << "\n";
sqlite3_close(db);
return nullptr;
}
// 3. Verify key by querying sqlite_master (fails immediately on wrong key)
sqlite3_stmt* count_stmt = nullptr;
if (sqlite3_prepare_v2(db, "SELECT count(*) FROM sqlite_master WHERE type='table';", -1, &count_stmt, nullptr) != SQLITE_OK) {
std::cerr << "[Crypto Error] Invalid database encryption passphrase or corrupted file: "
<< sqlite3_errmsg(db) << "\n";
sqlite3_close(db);
return nullptr;
}
int table_count = 0;
if (sqlite3_step(count_stmt) == SQLITE_ROW) {
table_count = sqlite3_column_int(count_stmt, 0);
}
sqlite3_finalize(count_stmt);
// 4. Enable foreign keys and WAL journaling
sqlite3_exec(db, "PRAGMA foreign_keys = ON;", nullptr, nullptr, nullptr);
sqlite3_exec(db, "PRAGMA journal_mode = WAL;", nullptr, nullptr, nullptr);
// 5. Bootstrap schema and default users whenever a brand-new DB file is created
if (is_new_db || table_count == 0) {
std::cout << "[Setup] New database detected. Initializing schema and seeding default accounts...\n";
try {
exec_or_throw(db, "BEGIN IMMEDIATE;", "begin bootstrap");
initialize_database_schema(db);
seed_default_users(db);
exec_or_throw(db, "COMMIT;", "commit bootstrap");
std::cout << "[Setup] Database initialized (Default logins: admin/admin123, reception/recep123, therapist/therapist123).\n";
} catch (const std::exception& ex) {
sqlite3_exec(db, "ROLLBACK;", nullptr, nullptr, nullptr);
std::cerr << "[Setup Error] " << ex.what() << "\n";
sqlite3_close(db);
// Remove half-initialized file so next launch retries cleanly
fs::remove(db_path, ec);
return nullptr;
}
}
return db;
}
// ============================================================================
// 5. LOGIN MENU & PORTAL ACTIONS
// ============================================================================
// ============================================================================
// 5. LOGIN MENU & PORTAL ACTIONS
// ============================================================================
std::string trim_ws(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

bool prompt_portal_login(pmis::UserRole portal_role, const std::string& portal_title) {
    std::cout << "\n======== " << portal_title << " (':q' to cancel) ========\n";

    std::string username, password;
    std::cout << "Username: ";
    std::getline(std::cin, username);
    username = trim_ws(username);
    if (username == ":q" || username == ":Q") {
        std::cout << "  [Cancelled] Login aborted.\n";
        return false;
    }

    std::cout << "Password: ";
    std::getline(std::cin, password);
    if (password == ":q" || password == ":Q") {
        std::cout << "  [Cancelled] Login aborted.\n";
        return false;
    }

    if (!pmis::login_portal(portal_role, username, password)) {
        std::cout << "\n[Login Failed] Invalid credentials, inactive account, wrong portal, or unlinked therapist profile.\n";
        return false;
    }
    return true;
}



void adminLoginAction() {
if (prompt_portal_login(pmis::UserRole::Admin, "Admin Portal Login")) {
AdminMenu adminMenu("Log Out", "Log out of Admin Dashboard and return to Login Menu");
adminMenu.display();
}
}
void receptionistLoginAction() {
if (prompt_portal_login(pmis::UserRole::Receptionist, "Receptionist Portal Login")) {
ReceptionistMenu receptionMenu("Log Out", "Log out of Receptionist Dashboard and return to Login Menu");
receptionMenu.display();
}
}
void therapistLoginAction() {
if (prompt_portal_login(pmis::UserRole::Therapist, "Therapist Portal Login")) {
TherapistMenu therapistMenu("Log Out", "Log out of Therapist Dashboard and return to Login Menu");
therapistMenu.display();
}
}
void aboutSystemAction() {
std::cout << "\n======== About PMIS ========\n"
<< "Physical Rehabilitation Clinic - Patient Medical Information System\n"
<< "Encrypted with SQLite3MultipleCiphers (ChaCha20-Poly1305).\n";
}
} // namespace
class LoginMenu : public Menu {
protected:
bool entryCheckMethod() override {
if (pmis::get_current_session().has_value()) {
std::cout << "\n[Invalid State] Active session detected on Login Menu. Logging out...\n";
pmis::logout_session();
}
return true;
}
void exitMethod() override {
pmis::logout_session();
std::cout << "\nProgram Successfully Terminated.\n";
}
public:
LoginMenu(std::string exitOptionName, std::string exitOptionHelpMessage)
: Menu(exitOptionName, exitOptionHelpMessage) {
this->currentNode = new Node("Patient Medical IS - Login Menu",
std::vector<Node*>{
new Node("Admin Login", adminLoginAction, "Log in to the Admin Dashboard for account management and financial audits."),
new Node("Receptionist Login", receptionistLoginAction, "Log in to the Receptionist Dashboard for patient registration, scheduling, and billing."),
new Node("Therapist Login", therapistLoginAction, "Log in to the Therapist Dashboard for assigned patient care and treatment logs."),
new Node("About", aboutSystemAction, "View information about the Patient Medical Information System.")
}
);
}
};
// ============================================================================
// 6. ENTRY POINT
// ============================================================================
int main() {
    const std::string db_file = "pmis_rehab_encrypted.db";

    std::string db_passphrase;
    if (const char* env_key = std::getenv("PMIS_DB_KEY")) {
        db_passphrase = env_key;
    } else {
        while (true) {
            std::cout << "Enter Master Database Encryption Passphrase (min 8 chars, ':q' to exit): ";
            if (!std::getline(std::cin, db_passphrase)) return 1;
            if (db_passphrase == ":q" || db_passphrase == ":Q") {
                std::cout << "Startup cancelled.\n";
                return 0;
            }
            if (db_passphrase.size() >= 8) break;
            std::cout << "  [!] Master passphrase must be at least 8 characters long.\n";
        }
    }

    if (db_passphrase.size() < 8) {
        std::cerr << "[Startup Error] Database encryption passphrase must be at least 8 characters.\n";
        return 1;
    }

    sqlite3* db = open_encrypted_database(db_file, db_passphrase);
    std::fill(db_passphrase.begin(), db_passphrase.end(), '\0');

    if (!db) {
        return 1;
    }

    pmis::bind_database(db);

    LoginMenu loginMenu("Terminate Program", "Exit the Patient Medical Information System");
    loginMenu.display();

    pmis::bind_database(nullptr);
    sqlite3_close(db);
    return 0;
}