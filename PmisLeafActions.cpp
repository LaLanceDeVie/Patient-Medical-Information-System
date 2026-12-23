#include "PmisLeafActions.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace pmis {

namespace {

sqlite3* g_db = nullptr;
std::optional<SessionContext> g_session;

struct StmtDeleter {
    void operator()(sqlite3_stmt* s) const noexcept {
        if (s) sqlite3_finalize(s);
    }
};
using StmtPtr = std::unique_ptr<sqlite3_stmt, StmtDeleter>;

void check_rc(int rc, sqlite3* db, const char* ctx) {
    if (rc != SQLITE_OK && rc != SQLITE_ROW && rc != SQLITE_DONE) {
        throw std::runtime_error(std::string(ctx) + ": " + (db ? sqlite3_errmsg(db) : "SQLite error"));
    }
}

StmtPtr prepare(sqlite3* db, const std::string& sql) {
    sqlite3_stmt* raw = nullptr;
    check_rc(sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr), db, "prepare");
    return StmtPtr(raw);
}

void exec_sql(sqlite3* db, const char* sql) {
    char* err = nullptr;
    if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string msg = err ? err : "SQLite exec error";
        sqlite3_free(err);
        throw std::runtime_error(msg);
    }
}

class DbTransaction {
public:
    explicit DbTransaction(sqlite3* db) : db_(db) { exec_sql(db_, "BEGIN IMMEDIATE;"); }
    ~DbTransaction() {
        if (!committed_ && db_) sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
    }
    void commit() {
        exec_sql(db_, "COMMIT;");
        committed_ = true;
    }
private:
    sqlite3* db_ = nullptr;
    bool committed_ = false;
};

void bind_text(sqlite3_stmt* s, int idx, const std::string& v) {
    sqlite3_bind_text(s, idx, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT);
}

void bind_opt_text(sqlite3_stmt* s, int idx, const std::optional<std::string>& v) {
    if (v) bind_text(s, idx, *v);
    else sqlite3_bind_null(s, idx);
}

void bind_opt_int64(sqlite3_stmt* s, int idx, const std::optional<int64_t>& v) {
    if (v) sqlite3_bind_int64(s, idx, *v);
    else sqlite3_bind_null(s, idx);
}

std::string col_text(sqlite3_stmt* s, int col) {
    const unsigned char* p = sqlite3_column_text(s, col);
    return p ? reinterpret_cast<const char*>(p) : "";
}

std::string col_text_or(sqlite3_stmt* s, int col, const std::string& fallback = "-") {
    if (sqlite3_column_type(s, col) == SQLITE_NULL) return fallback;
    std::string val = col_text(s, col);
    return val.empty() ? fallback : val;
}

// ============================================================================
// CONSOLE I/O & VALIDATION HELPERS (Supports ':q' Abort on Any Prompt)
// ============================================================================
struct OperationCancelled : public std::exception {
    const char* what() const noexcept override {
        return "Operation cancelled by user.";
    }
};

std::string trim(const std::string& str) {
    size_t start = 0;
    while (start < str.size() && std::isspace(static_cast<unsigned char>(str[start]))) ++start;
    size_t end = str.size();
    while (end > start && std::isspace(static_cast<unsigned char>(str[end - 1]))) --end;
    return str.substr(start, end - start);
}

bool is_quit_command(const std::string& s) {
    return (s == ":q" || s == ":Q");
}

std::string read_required_line(const std::string& prompt) {
    while (true) {
        std::cout << prompt;
        std::string line;
        if (!std::getline(std::cin, line)) throw std::runtime_error("Input stream closed.");
        line = trim(line);
        if (is_quit_command(line)) throw OperationCancelled{};
        if (!line.empty()) return line;
        std::cout << "  [!] Input cannot be empty (or enter ':q' to cancel).\n";
    }
}

std::optional<std::string> read_optional_line(const std::string& prompt) {
    std::cout << prompt;
    std::string line;
    if (!std::getline(std::cin, line)) throw std::runtime_error("Input stream closed.");
    line = trim(line);
    if (is_quit_command(line)) throw OperationCancelled{};
    if (line.empty()) return std::nullopt;
    return line;
}

bool confirm_action(const std::string& prompt) {
    std::cout << prompt << " [y/N] (or ':q' to cancel): ";
    std::string ans;
    if (!std::getline(std::cin, ans)) return false;
    ans = trim(ans);
    if (is_quit_command(ans)) throw OperationCancelled{};
    return (ans == "y" || ans == "Y");
}


std::string read_new_password_with_confirm(const std::string& label = "Password") {
    constexpr size_t kMinPasswordLength = 8;
    while (true) {
        std::string pw1 = read_required_line(label + " (min 8 chars, ':q' to cancel): ");
        if (pw1.size() < kMinPasswordLength) {
            std::cout << "  [!] Password must be at least " << kMinPasswordLength << " characters long.\n";
            continue;
        }
        std::string pw2 = read_required_line("Confirm " + label + ": ");
        if (pw1 != pw2) {
            std::cout << "  [!] Passwords do not match. Please try again.\n";
            continue;
        }
        return pw1;
    }
}

int64_t read_int64(const std::string& prompt, int64_t min_val, int64_t max_val) {
    while (true) {
        std::string line = read_required_line(prompt);
        try {
            size_t pos = 0;
            int64_t val = std::stoll(line, &pos);
            if (pos == line.size() && val >= min_val && val <= max_val) return val;
        } catch (...) {}
        std::cout << "  [!] Enter an integer between " << min_val << " and " << max_val << ".\n";
    }
}

std::optional<int64_t> read_optional_int64(const std::string& prompt, int64_t min_val, int64_t max_val) {
    while (true) {
        auto opt = read_optional_line(prompt);
        if (!opt) return std::nullopt;
        try {
            size_t pos = 0;
            int64_t val = std::stoll(*opt, &pos);
            if (pos == opt->size() && val >= min_val && val <= max_val) return val;
        } catch (...) {}
        std::cout << "  [!] Enter an integer between " << min_val << " and " << max_val << " or press Enter to skip.\n";
    }
}

bool is_valid_date_iso(const std::string& d) {
    if (d.size() != 10 || d[4] != '-' || d[7] != '-') return false;
    for (size_t i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) continue;
        if (!std::isdigit(static_cast<unsigned char>(d[i]))) return false;
    }
    int m = std::stoi(d.substr(5, 2));
    int day = std::stoi(d.substr(8, 2));
    return (m >= 1 && m <= 12 && day >= 1 && day <= 31);
}

std::string read_date_iso(const std::string& prompt) {
    while (true) {
        std::string d = read_required_line(prompt);
        if (is_valid_date_iso(d)) return d;
        std::cout << "  [!] Invalid date format. Use YYYY-MM-DD.\n";
    }
}

bool is_valid_time_24h(const std::string& t) {
    if (t.size() != 5 || t[2] != ':') return false;
    if (!std::isdigit(static_cast<unsigned char>(t[0])) ||
        !std::isdigit(static_cast<unsigned char>(t[1])) ||
        !std::isdigit(static_cast<unsigned char>(t[3])) ||
        !std::isdigit(static_cast<unsigned char>(t[4]))) return false;
    int hh = std::stoi(t.substr(0, 2));
    int mm = std::stoi(t.substr(3, 2));
    return (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59);
}

std::string read_time_24h(const std::string& prompt) {
    while (true) {
        std::string t = read_required_line(prompt);
        if (is_valid_time_24h(t)) return t;
        std::cout << "  [!] Invalid time format. Use 24-hour HH:MM.\n";
    }
}

int64_t read_money_cents(const std::string& prompt, int64_t max_cents = 10000000000LL) {
    while (true) {
        std::string s = read_required_line(prompt);
        size_t dot = s.find('.');
        std::string whole = (dot == std::string::npos) ? s : s.substr(0, dot);
        std::string frac = (dot == std::string::npos) ? "00" : s.substr(dot + 1);

        if (whole.empty() || frac.size() > 2 ||
            !std::all_of(whole.begin(), whole.end(), ::isdigit) ||
            !std::all_of(frac.begin(), frac.end(), ::isdigit)) {
            std::cout << "  [!] Enter a valid positive amount (e.g., 500 or 500.50).\n";
            continue;
        }
        while (frac.size() < 2) frac.push_back('0');
        try {
            int64_t cents = std::stoll(whole) * 100 + std::stoll(frac);
            if (cents > 0 && cents <= max_cents) return cents;
        } catch (...) {}
        std::cout << "  [!] Amount must be > 0 and <= " << (max_cents / 100) << "."
                  << std::setw(2) << std::setfill('0') << (max_cents % 100) << ".\n";
    }
}

std::string format_cents(int64_t cents) {
    bool neg = cents < 0;
    int64_t abs_c = neg ? -cents : cents;
    std::ostringstream oss;
    if (neg) oss << "-";
    oss << (abs_c / 100) << "." << std::setw(2) << std::setfill('0') << (abs_c % 100);
    return oss.str();
}

std::string today_iso_local() {
    std::time_t now = std::time(nullptr);
    std::tm local_tm{};
#if defined(_WIN32)
    localtime_s(&local_tm, &now);
#else
    localtime_r(&now, &local_tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", &local_tm);
    return std::string(buf);
}

const SessionContext& require_session(UserRole expected) {
    if (!g_db) throw std::runtime_error("Database connection is not bound.");
    if (!g_session) throw std::runtime_error("No active user session.");
    if (g_session->role != expected) throw std::runtime_error("Access denied: role mismatch.");
    if (expected == UserRole::Therapist && (!g_session->therapist_id || *g_session->therapist_id <= 0)) {
        throw std::runtime_error("Access denied: therapist profile not linked.");
    }
    return *g_session;
}

template <typename Fn>
void run_guarded(UserRole expected_role, Fn&& fn) {
    try {
        const SessionContext& session = require_session(expected_role);
        std::cout << "(Tip: Type ':q' at any prompt to cancel this operation)\n";
        fn(g_db, session);
    } catch (const OperationCancelled&) {
        std::cout << "  [Cancelled] Operation aborted.\n";
    } catch (const std::exception& ex) {
        std::cerr << "  [Error] " << ex.what() << "\n";
    }
}

int64_t prompt_and_verify_patient_reception(sqlite3* db) {
    auto search = read_optional_line("Search Patient by Name/Phone (or Enter to enter ID directly): ");
    if (search) {
        auto s_stmt = prepare(db,
            "SELECT patient_id, first_name, last_name, phone FROM patients "
            "WHERE first_name LIKE ? OR last_name LIKE ? OR phone LIKE ? "
            "ORDER BY last_name, first_name LIMIT 20;");
        std::string like = "%" + *search + "%";
        bind_text(s_stmt.get(), 1, like);
        bind_text(s_stmt.get(), 2, like);
        bind_text(s_stmt.get(), 3, like);
        while (sqlite3_step(s_stmt.get()) == SQLITE_ROW) {
            std::cout << "  [" << sqlite3_column_int64(s_stmt.get(), 0) << "] "
                      << col_text(s_stmt.get(), 1) << " " << col_text(s_stmt.get(), 2)
                      << " (" << col_text(s_stmt.get(), 3) << ")\n";
        }
    }

    int64_t pid = read_int64("Enter Patient ID: ", 1, 1000000000);
    auto stmt = prepare(db, "SELECT first_name, last_name FROM patients WHERE patient_id = ?;");
    sqlite3_bind_int64(stmt.get(), 1, pid);
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) {

throw std::runtime_error("Patient ID not found.");
}
std::cout << "Patient: [" << pid << "] " << col_text(stmt.get(), 0) << " " << col_text(stmt.get(), 1) << "\n";
return pid;
}
int64_t prompt_and_verify_patient_therapist(sqlite3* db, int64_t therapist_id) {
auto list_stmt = prepare(db,
"SELECT p.patient_id, p.first_name, p.last_name, p.phone FROM patients p "
"WHERE EXISTS (SELECT 1 FROM schedule s WHERE s.patient_id = p.patient_id AND s.therapist_id = ?) "
"   OR EXISTS (SELECT 1 FROM appointments a WHERE a.patient_id = p.patient_id AND a.therapist_id = ?) "
"   OR EXISTS (SELECT 1 FROM initial_assessments ia WHERE ia.patient_id = p.patient_id AND ia.therapist_id = ?) "
"ORDER BY p.last_name, p.first_name;");
sqlite3_bind_int64(list_stmt.get(), 1, therapist_id);
sqlite3_bind_int64(list_stmt.get(), 2, therapist_id);
sqlite3_bind_int64(list_stmt.get(), 3, therapist_id);
std::cout << "Your Assigned Patients:\n";
while (sqlite3_step(list_stmt.get()) == SQLITE_ROW) {
std::cout << "  [" << sqlite3_column_int64(list_stmt.get(), 0) << "] "
<< col_text(list_stmt.get(), 1) << " " << col_text(list_stmt.get(), 2)
<< " (" << col_text(list_stmt.get(), 3) << ")\n";
}
int64_t pid = read_int64("Enter Assigned Patient ID: ", 1, 1000000000);
auto chk = prepare(db,
"SELECT first_name, last_name FROM patients p WHERE p.patient_id = ? AND ("
"  EXISTS (SELECT 1 FROM schedule s WHERE s.patient_id = p.patient_id AND s.therapist_id = ?) OR "
"  EXISTS (SELECT 1 FROM appointments a WHERE a.patient_id = p.patient_id AND a.therapist_id = ?) OR "
"  EXISTS (SELECT 1 FROM initial_assessments ia WHERE ia.patient_id = p.patient_id AND ia.therapist_id = ?)"
");");
sqlite3_bind_int64(chk.get(), 1, pid);
sqlite3_bind_int64(chk.get(), 2, therapist_id);
sqlite3_bind_int64(chk.get(), 3, therapist_id);
sqlite3_bind_int64(chk.get(), 4, therapist_id);
if (sqlite3_step(chk.get()) != SQLITE_ROW) {
throw std::runtime_error("Access denied: patient is not assigned to your clinical caseload.");
}
std::cout << "Patient: [" << pid << "] " << col_text(chk.get(), 0) << " " << col_text(chk.get(), 1) << "\n";
return pid;
}
void print_active_therapists(sqlite3* db) {
auto stmt = prepare(db,
"SELECT therapist_id, first_name, last_name, specialization "
"FROM therapists WHERE is_active = 1 ORDER BY last_name, first_name;");
std::cout << "Active Therapists:\n";
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "  [" << sqlite3_column_int64(stmt.get(), 0) << "] "
<< col_text(stmt.get(), 1) << " " << col_text(stmt.get(), 2)
<< " (" << col_text(stmt.get(), 3) << ")\n";
}
}
} // namespace
// ============================================================================
// SESSION & CONNECTION MANAGEMENT
// ============================================================================
void bind_database(sqlite3* db) {
g_db = db;
if (g_db) {
exec_sql(g_db, "PRAGMA foreign_keys = ON;");
}
}
bool login_portal(UserRole expected_portal, const std::string& username, const std::string& password_hash) {
if (!g_db) return false;
auto stmt = prepare(g_db, "SELECT user_id, password_hash, role, is_active FROM users WHERE username = ?;");
bind_text(stmt.get(), 1, username);
if (sqlite3_step(stmt.get()) != SQLITE_ROW) return false;
int64_t user_id = sqlite3_column_int64(stmt.get(), 0);
std::string stored_hash = col_text(stmt.get(), 1);
std::string role_str = col_text(stmt.get(), 2);
int is_active = sqlite3_column_int(stmt.get(), 3);
if (is_active != 1 || stored_hash != password_hash) return false;
UserRole actual_role = UserRole::Receptionist;
if (role_str == "admin") actual_role = UserRole::Admin;
else if (role_str == "therapist") actual_role = UserRole::Therapist;
else if (role_str == "receptionist") actual_role = UserRole::Receptionist;
else return false;
if (actual_role != expected_portal) return false;
SessionContext ctx{user_id, username, actual_role, std::nullopt};
if (actual_role == UserRole::Therapist) {
auto t_stmt = prepare(g_db, "SELECT therapist_id, is_active FROM therapists WHERE user_id = ?;");
sqlite3_bind_int64(t_stmt.get(), 1, user_id);
if (sqlite3_step(t_stmt.get()) != SQLITE_ROW || sqlite3_column_int(t_stmt.get(), 1) != 1) {
return false;
}
ctx.therapist_id = sqlite3_column_int64(t_stmt.get(), 0);
}
g_session = ctx;
return true;
}
void logout_session() {
g_session.reset();
}
std::optional<SessionContext> get_current_session() {
return g_session;
}
// ============================================================================
// ADMIN END-NODE ACTIONS
// ============================================================================
// [1.1] Create New System User
void admin_create_user() {
    run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
        std::cout << "\n=== [1.1] Create New System User ===\n";
        std::string username = read_required_line("Username: ");
        std::string pw = read_new_password_with_confirm("Password");

        std::cout << "Role: [1] Admin  [2] Receptionist  [3] Therapist\n";
        int64_t r = read_int64("Choice: ", 1, 3);
        std::string role_str = (r == 1) ? "admin" : (r == 2) ? "receptionist" : "therapist";

        auto stmt = prepare(db, "INSERT INTO users (username, password_hash, role) VALUES (?, ?, ?);");
        bind_text(stmt.get(), 1, username);
        bind_text(stmt.get(), 2, pw);
        bind_text(stmt.get(), 3, role_str);
        check_rc(sqlite3_step(stmt.get()), db, "admin_create_user");

        std::cout << "User created (user_id = " << sqlite3_last_insert_rowid(db) << ", role = " << role_str << ").\n";
        if (r == 3) {
            std::cout << "Note: Run [1.2] Link Therapist Profile to User Login before this therapist signs in.\n";
        }
    });
}


void admin_link_therapist_to_user() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [1.2] Link Therapist Profile to User Login ===\n";
std::cout << "Unlinked Therapist Users:\n";
auto u_stmt = prepare(db,
"SELECT u.user_id, u.username FROM users u "
"WHERE u.role = 'therapist' AND u.is_active = 1 "
"  AND NOT EXISTS (SELECT 1 FROM therapists t WHERE t.user_id = u.user_id);");
while (sqlite3_step(u_stmt.get()) == SQLITE_ROW) {
std::cout << "  user_id=" << sqlite3_column_int64(u_stmt.get(), 0)
<< " | username=" << col_text(u_stmt.get(), 1) << "\n";
}
std::cout << "Unlinked Therapist Profiles:\n";
auto t_stmt = prepare(db,
"SELECT therapist_id, first_name, last_name, license_number FROM therapists WHERE user_id IS NULL;");
while (sqlite3_step(t_stmt.get()) == SQLITE_ROW) {
std::cout << "  therapist_id=" << sqlite3_column_int64(t_stmt.get(), 0)
<< " | " << col_text(t_stmt.get(), 1) << " " << col_text(t_stmt.get(), 2)
<< " (Lic: " << col_text(t_stmt.get(), 3) << ")\n";
}
int64_t uid = read_int64("Enter user_id: ", 1, 1000000000);
int64_t tid = read_int64("Enter therapist_id: ", 1, 1000000000);
auto chk = prepare(db, "SELECT 1 FROM users WHERE user_id = ? AND role = 'therapist';");
sqlite3_bind_int64(chk.get(), 1, uid);
if (sqlite3_step(chk.get()) != SQLITE_ROW) {
std::cout << "  [!] Invalid therapist user_id.\n";
return;
}
auto upd = prepare(db, "UPDATE therapists SET user_id = ? WHERE therapist_id = ?;");
sqlite3_bind_int64(upd.get(), 1, uid);
sqlite3_bind_int64(upd.get(), 2, tid);
check_rc(sqlite3_step(upd.get()), db, "admin_link_therapist_to_user");
std::cout << (sqlite3_changes(db) > 0 ? "Linked successfully.\n" : "  [!] Therapist ID not found.\n");
});
}
void admin_view_all_users() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [1.3] All User Accounts ===\n";
auto stmt = prepare(db,
"SELECT u.user_id, u.username, u.role, u.is_active, u.created_at, "
"       t.first_name || ' ' || t.last_name "
"FROM users u LEFT JOIN therapists t ON t.user_id = u.user_id ORDER BY u.user_id;");
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "ID: " << sqlite3_column_int64(stmt.get(), 0)
<< " | Username: " << col_text(stmt.get(), 1)
<< " | Role: " << col_text(stmt.get(), 2)
<< " | Active: " << (sqlite3_column_int(stmt.get(), 3) ? "Yes" : "No")
<< " | Linked PT: " << col_text_or(stmt.get(), 5)
<< " | Created: " << col_text(stmt.get(), 4) << "\n";
}
});
}
void admin_toggle_user_active() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== [1.4] Toggle User Active Status ===\n";
int64_t uid = read_int64("Enter User ID: ", 1, 1000000000);
if (uid == session.user_id) {
std::cout << "  [!] Cannot deactivate your own currently logged-in admin account.\n";
return;
}
if (!confirm_action("Toggle active status for User ID " + std::to_string(uid) + "?")) return;
auto stmt = prepare(db,
"UPDATE users SET is_active = CASE WHEN is_active = 1 THEN 0 ELSE 1 END WHERE user_id = ?;");
sqlite3_bind_int64(stmt.get(), 1, uid);
check_rc(sqlite3_step(stmt.get()), db, "admin_toggle_user_active");
std::cout << (sqlite3_changes(db) > 0 ? "User status toggled.\n" : "  [!] User ID not found.\n");
});
}


// [1.5] Reset User Password
void admin_reset_user_password() {
    run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
        std::cout << "\n=== [1.5] Reset User Password ===\n";
        int64_t uid = read_int64("Enter User ID: ", 1, 1000000000);
        std::string pw = read_new_password_with_confirm("New Password");

        auto stmt = prepare(db, "UPDATE users SET password_hash = ? WHERE user_id = ?;");
        bind_text(stmt.get(), 1, pw);
        sqlite3_bind_int64(stmt.get(), 2, uid);
        check_rc(sqlite3_step(stmt.get()), db, "admin_reset_user_password");
        std::cout << (sqlite3_changes(db) > 0 ? "Password reset.\n" : "  [!] User ID not found.\n");
    });
}


void admin_register_therapist() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.1] Register New Therapist Profile ===\n";
std::string fname = read_required_line("First Name: ");
std::string lname = read_required_line("Last Name: ");
std::string spec = read_required_line("Specialization: ");
std::string lic = read_required_line("License Number: ");
std::string phone = read_required_line("Phone: ");
auto uid = read_optional_int64("Optional User ID to link (Enter to skip): ", 1, 1000000000);
auto stmt = prepare(db,
"INSERT INTO therapists (user_id, first_name, last_name, specialization, license_number, phone) "
"VALUES (?, ?, ?, ?, ?, ?);");
bind_opt_int64(stmt.get(), 1, uid);
bind_text(stmt.get(), 2, fname);
bind_text(stmt.get(), 3, lname);
bind_text(stmt.get(), 4, spec);
bind_text(stmt.get(), 5, lic);
bind_text(stmt.get(), 6, phone);
check_rc(sqlite3_step(stmt.get()), db, "admin_register_therapist");
std::cout << "Therapist profile created (therapist_id = " << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void admin_edit_therapist() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.2] View / Edit Therapist Profile ===\n";
auto list_stmt = prepare(db,
"SELECT therapist_id, first_name, last_name, specialization, license_number, phone, is_active "
"FROM therapists ORDER BY therapist_id;");
while (sqlite3_step(list_stmt.get()) == SQLITE_ROW) {
std::cout << "ID: " << sqlite3_column_int64(list_stmt.get(), 0)
<< " | " << col_text(list_stmt.get(), 1) << " " << col_text(list_stmt.get(), 2)
<< " | Spec: " << col_text(list_stmt.get(), 3)
<< " | Lic: " << col_text(list_stmt.get(), 4)
<< " | Phone: " << col_text(list_stmt.get(), 5)
<< " | Active: " << (sqlite3_column_int(list_stmt.get(), 6) ? "Yes" : "No") << "\n";
}
int64_t tid = read_int64("Enter Therapist ID to edit: ", 1, 1000000000);
auto cur = prepare(db, "SELECT specialization, license_number, phone FROM therapists WHERE therapist_id = ?;");
sqlite3_bind_int64(cur.get(), 1, tid);
if (sqlite3_step(cur.get()) != SQLITE_ROW) {
std::cout << "  [!] Therapist ID not found.\n";
return;
}
std::string c_spec = col_text(cur.get(), 0);
std::string c_lic = col_text(cur.get(), 1);
std::string c_phone = col_text(cur.get(), 2);
auto n_spec = read_optional_line("Specialization [" + c_spec + "]: ");
auto n_lic = read_optional_line("License Number [" + c_lic + "]: ");
auto n_phone = read_optional_line("Phone [" + c_phone + "]: ");
auto upd = prepare(db,
"UPDATE therapists SET specialization = ?, license_number = ?, phone = ? WHERE therapist_id = ?;");
bind_text(upd.get(), 1, n_spec.value_or(c_spec));
bind_text(upd.get(), 2, n_lic.value_or(c_lic));
bind_text(upd.get(), 3, n_phone.value_or(c_phone));
sqlite3_bind_int64(upd.get(), 4, tid);
check_rc(sqlite3_step(upd.get()), db, "admin_edit_therapist");
std::cout << "Therapist profile updated.\n";
});
}
void admin_toggle_therapist_active() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.3] Toggle Therapist Active Status ===\n";
int64_t tid = read_int64("Enter Therapist ID: ", 1, 1000000000);
if (!confirm_action("Toggle active status for Therapist ID " + std::to_string(tid) + "?")) return;
auto stmt = prepare(db,
"UPDATE therapists SET is_active = CASE WHEN is_active = 1 THEN 0 ELSE 1 END WHERE therapist_id = ?;");
sqlite3_bind_int64(stmt.get(), 1, tid);
check_rc(sqlite3_step(stmt.get()), db, "admin_toggle_therapist_active");
std::cout << (sqlite3_changes(db) > 0 ? "Therapist status toggled.\n" : "  [!] Therapist ID not found.\n");
});
}
void admin_report_revenue_summary() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [3.1] Clinic Revenue Summary ===\n";
std::string start_d = read_date_iso("Start Date (YYYY-MM-DD): ");
std::string end_d = read_date_iso("End Date   (YYYY-MM-DD): ");
auto stmt = prepare(db,
"SELECT "
"  COALESCE(SUM(CASE WHEN transaction_type = 'invoice' THEN amount_cents END), 0), "
"  COALESCE(SUM(CASE WHEN transaction_type = 'void' THEN amount_cents END), 0), "
"  COALESCE(SUM(CASE WHEN transaction_type = 'payment' AND payment_method = 'cash' THEN amount_cents END), 0), "
"  COALESCE(SUM(CASE WHEN transaction_type = 'payment' AND payment_method = 'cbe_bank' THEN amount_cents END), 0), "
"  COALESCE(SUM(CASE WHEN transaction_type = 'refund' AND payment_method = 'cash' THEN amount_cents END), 0), "
"  COALESCE(SUM(CASE WHEN transaction_type = 'refund' AND payment_method = 'cbe_bank' THEN amount_cents END), 0) "
"FROM transactions WHERE date(transaction_date) BETWEEN ? AND ?;");
bind_text(stmt.get(), 1, start_d);
bind_text(stmt.get(), 2, end_d);
check_rc(sqlite3_step(stmt.get()), db, "admin_report_revenue_summary");
int64_t inv = sqlite3_column_int64(stmt.get(), 0);
int64_t vd = sqlite3_column_int64(stmt.get(), 1);
int64_t cash_in = sqlite3_column_int64(stmt.get(), 2);
int64_t cbe_in = sqlite3_column_int64(stmt.get(), 3);
int64_t cash_out = sqlite3_column_int64(stmt.get(), 4);
int64_t cbe_out = sqlite3_column_int64(stmt.get(), 5);
std::cout << "\nPeriod: " << start_d << " to " << end_d << "\n"
<< "  Gross Invoiced : " << format_cents(inv) << "\n"
<< "  Total Voided   : " << format_cents(vd) << "\n"
<< "  Cash Collected : " << format_cents(cash_in) << " | Cash Refunded: " << format_cents(cash_out)
<< " | Net Cash: " << format_cents(cash_in - cash_out) << "\n"
<< "  CBE Collected  : " << format_cents(cbe_in) << " | CBE Refunded : " << format_cents(cbe_out)
<< " | Net CBE : " << format_cents(cbe_in - cbe_out) << "\n"
<< "  NET INFLOW     : " << format_cents((cash_in - cash_out) + (cbe_in - cbe_out)) << "\n";
});
}
void admin_audit_cbe_reference() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [3.2] CBE Bank Reference Audit ===\n";
auto ref = read_optional_line("Enter FT Reference Code (or Enter for latest 25): ");
std::string sql =
"SELECT tx.transaction_id, tx.transaction_date, tx.transaction_type, tx.reference_code, "
"       tx.amount_cents, p.first_name || ' ' || p.last_name, u.username "
"FROM transactions tx "
"JOIN patients p ON p.patient_id = tx.patient_id "
"JOIN users u ON u.user_id = tx.recorded_by "
"WHERE tx.payment_method = 'cbe_bank' ";
if (ref) sql += "AND tx.reference_code LIKE ? ";
sql += "ORDER BY tx.transaction_id DESC LIMIT 25;";
auto stmt = prepare(db, sql);
if (ref) bind_text(stmt.get(), 1, "%" + *ref + "%");
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "TX#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1)
<< " | " << col_text(stmt.get(), 2)
<< " | FT: " << col_text(stmt.get(), 3)
<< " | Amt: " << format_cents(sqlite3_column_int64(stmt.get(), 4))
<< " | Patient: " << col_text(stmt.get(), 5)
<< " | By: " << col_text(stmt.get(), 6) << "\n";
}
});
}
void admin_audit_voids_and_refunds() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [3.3] Voids & Refunds Audit Trail ===\n";
std::string start_d = read_date_iso("Start Date (YYYY-MM-DD): ");
std::string end_d = read_date_iso("End Date   (YYYY-MM-DD): ");
auto stmt = prepare(db,
"SELECT tx.transaction_id, tx.transaction_date, tx.transaction_type, "
"       tx.reference_transaction_id, tx.amount_cents, tx.payment_method, "
"       tx.notes, p.first_name || ' ' || p.last_name, u.username "
"FROM transactions tx "
"JOIN patients p ON p.patient_id = tx.patient_id "
"JOIN users u ON u.user_id = tx.recorded_by "
"WHERE tx.transaction_type IN ('void', 'refund') "
"  AND date(tx.transaction_date) BETWEEN ? AND ? "
"ORDER BY tx.transaction_id DESC;");
bind_text(stmt.get(), 1, start_d);
bind_text(stmt.get(), 2, end_d);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "TX#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1)
<< " | " << col_text(stmt.get(), 2)
<< " (Parent TX#" << sqlite3_column_int64(stmt.get(), 3) << ")"
<< " | Amt: " << format_cents(sqlite3_column_int64(stmt.get(), 4))
<< " | Method: " << col_text_or(stmt.get(), 5)
<< " | Patient: " << col_text(stmt.get(), 7)
<< " | Staff: " << col_text(stmt.get(), 8)
<< " | Reason: " << col_text_or(stmt.get(), 6) << "\n";
}
});
}
void admin_report_outstanding_balances() {
run_guarded(UserRole::Admin, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [3.4] Outstanding Patient Balances ===\n";
auto stmt = prepare(db,
"SELECT p.patient_id, p.first_name || ' ' || p.last_name, p.phone, "
"  SUM(CASE tx.transaction_type WHEN 'invoice' THEN tx.amount_cents ELSE 0 END) AS inv_sum, "
"  SUM(CASE tx.transaction_type WHEN 'payment' THEN tx.amount_cents ELSE 0 END) AS pay_sum, "
"  SUM(CASE tx.transaction_type "
"        WHEN 'invoice' THEN tx.amount_cents WHEN 'refund' THEN tx.amount_cents "
"        WHEN 'void' THEN -tx.amount_cents WHEN 'payment' THEN -tx.amount_cents "
"      END) AS net_due "
"FROM patients p JOIN transactions tx ON tx.patient_id = p.patient_id "
"GROUP BY p.patient_id HAVING net_due > 0 ORDER BY net_due DESC;");
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Patient [" << sqlite3_column_int64(stmt.get(), 0) << "] "
<< col_text(stmt.get(), 1)
<< " | Phone: " << col_text(stmt.get(), 2)
<< " | Invoiced: " << format_cents(sqlite3_column_int64(stmt.get(), 3))
<< " | Paid: " << format_cents(sqlite3_column_int64(stmt.get(), 4))
<< " | Net Due: " << format_cents(sqlite3_column_int64(stmt.get(), 5)) << "\n";
}
});
}
// ============================================================================
// RECEPTIONIST END-NODE ACTIONS
// ============================================================================
void reception_register_patient() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [1.1] Register New Patient ===\n";
std::string fname = read_required_line("First Name: ");
std::string lname = read_required_line("Last Name: ");
std::string dob = read_date_iso("Date of Birth (YYYY-MM-DD): ");
std::cout << "Gender: [1] M  [2] F  [3] Other\n";
int64_t g = read_int64("Choice: ", 1, 3);
std::string gender = (g == 1) ? "M" : (g == 2) ? "F" : "Other";
std::string phone = read_required_line("Phone: ");
auto address = read_optional_line("Address (optional): ");
std::string ec_name = read_required_line("Emergency Contact Name: ");
std::string ec_phone = read_required_line("Emergency Contact Phone: ");
DbTransaction tx(db);
auto p_stmt = prepare(db,
"INSERT INTO patients (first_name, last_name, date_of_birth, gender, phone, "
"address, emergency_contact_name, emergency_contact_phone) VALUES (?, ?, ?, ?, ?, ?, ?, ?);");
bind_text(p_stmt.get(), 1, fname);
bind_text(p_stmt.get(), 2, lname);
bind_text(p_stmt.get(), 3, dob);
bind_text(p_stmt.get(), 4, gender);
bind_text(p_stmt.get(), 5, phone);
bind_opt_text(p_stmt.get(), 6, address);
bind_text(p_stmt.get(), 7, ec_name);
bind_text(p_stmt.get(), 8, ec_phone);
check_rc(sqlite3_step(p_stmt.get()), db, "reception_register_patient");
int64_t pid = sqlite3_last_insert_rowid(db);
if (confirm_action("Record baseline medical history now?")) {
auto cond = read_optional_line("Chronic Conditions: ");
auto allergies = read_optional_line("Allergies: ");
auto meds = read_optional_line("Current Medications: ");
auto surg = read_optional_line("Past Surgeries: ");
auto contra = read_optional_line("Contraindications: ");
auto mh = prepare(db,
"INSERT INTO medical_histories (patient_id, chronic_conditions, allergies, "
"current_medications, past_surgeries, contraindications) VALUES (?, ?, ?, ?, ?, ?);");
sqlite3_bind_int64(mh.get(), 1, pid);
bind_opt_text(mh.get(), 2, cond);
bind_opt_text(mh.get(), 3, allergies);
bind_opt_text(mh.get(), 4, meds);
bind_opt_text(mh.get(), 5, surg);
bind_opt_text(mh.get(), 6, contra);
check_rc(sqlite3_step(mh.get()), db, "reception_register_patient_mh");
}
tx.commit();
std::cout << "Patient registered (patient_id = " << pid << ").\n";
});
}
void reception_edit_patient_demographics() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== View / Edit Patient Demographics ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto stmt = prepare(db,
"SELECT first_name, last_name, date_of_birth, gender, phone, address, "
"       emergency_contact_name, emergency_contact_phone "
"FROM patients WHERE patient_id = ?;");
sqlite3_bind_int64(stmt.get(), 1, pid);
sqlite3_step(stmt.get());
std::string phone = col_text(stmt.get(), 4);
std::string addr = col_text_or(stmt.get(), 5, "");
std::string ec_name = col_text(stmt.get(), 6);
std::string ec_phone = col_text(stmt.get(), 7);
std::cout << "Name: " << col_text(stmt.get(), 0) << " " << col_text(stmt.get(), 1)
<< " | DOB: " << col_text(stmt.get(), 2) << " | Gender: " << col_text(stmt.get(), 3) << "\n"
<< "Phone: " << phone << " | Address: " << (addr.empty() ? "-" : addr) << "\n"
<< "Emergency Contact: " << ec_name << " (" << ec_phone << ")\n";
if (!confirm_action("Update contact details?")) return;
auto n_phone = read_optional_line("Phone [" + phone + "]: ");
auto n_addr = read_optional_line("Address [" + addr + "]: ");
auto n_ec_name = read_optional_line("Emergency Contact Name [" + ec_name + "]: ");
auto n_ec_phone = read_optional_line("Emergency Contact Phone [" + ec_phone + "]: ");
auto upd = prepare(db,
"UPDATE patients SET phone = ?, address = ?, emergency_contact_name = ?, "
"emergency_contact_phone = ? WHERE patient_id = ?;");
bind_text(upd.get(), 1, n_phone.value_or(phone));
std::string f_addr = n_addr.value_or(addr);
if (f_addr.empty()) sqlite3_bind_null(upd.get(), 2);
else bind_text(upd.get(), 2, f_addr);
bind_text(upd.get(), 3, n_ec_name.value_or(ec_name));
bind_text(upd.get(), 4, n_ec_phone.value_or(ec_phone));
sqlite3_bind_int64(upd.get(), 5, pid);
check_rc(sqlite3_step(upd.get()), db, "reception_edit_patient_demographics");
std::cout << "Demographics updated.\n";
});
}
void reception_update_medical_history() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== View / Update Baseline Medical History ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto stmt = prepare(db,
"SELECT chronic_conditions, allergies, current_medications, past_surgeries, contraindications, updated_at "
"FROM medical_histories WHERE patient_id = ?;");
sqlite3_bind_int64(stmt.get(), 1, pid);
if (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Last Updated: " << col_text(stmt.get(), 5) << "\n"
<< "  Conditions       : " << col_text_or(stmt.get(), 0) << "\n"
<< "  Allergies        : " << col_text_or(stmt.get(), 1) << "\n"
<< "  Medications      : " << col_text_or(stmt.get(), 2) << "\n"
<< "  Past Surgeries   : " << col_text_or(stmt.get(), 3) << "\n"
<< "  Contraindications: " << col_text_or(stmt.get(), 4) << "\n";
} else {
std::cout << "No baseline medical history recorded yet.\n";
}
if (!confirm_action("Write updated baseline medical history?")) return;
auto cond = read_optional_line("Chronic Conditions: ");
auto allergies = read_optional_line("Allergies: ");
auto meds = read_optional_line("Current Medications: ");
auto surg = read_optional_line("Past Surgeries: ");
auto contra = read_optional_line("Contraindications: ");
auto up = prepare(db,
"INSERT INTO medical_histories (patient_id, chronic_conditions, allergies, current_medications, past_surgeries, contraindications) "
"VALUES (?, ?, ?, ?, ?, ?) "
"ON CONFLICT(patient_id) DO UPDATE SET "
"  chronic_conditions = excluded.chronic_conditions, "
"  allergies = excluded.allergies, "
"  current_medications = excluded.current_medications, "
"  past_surgeries = excluded.past_surgeries, "
"  contraindications = excluded.contraindications, "
"  updated_at = datetime('now');");
sqlite3_bind_int64(up.get(), 1, pid);
bind_opt_text(up.get(), 2, cond);
bind_opt_text(up.get(), 3, allergies);
bind_opt_text(up.get(), 4, meds);
bind_opt_text(up.get(), 5, surg);
bind_opt_text(up.get(), 6, contra);
check_rc(sqlite3_step(up.get()), db, "reception_update_medical_history");
std::cout << "Medical history saved.\n";
});
}
void reception_create_recurring_schedule() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== [2.1] Create Recurring Weekly Schedule ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
print_active_therapists(db);
int64_t tid = read_int64("Select Therapist ID: ", 1, 1000000000);
int dow = static_cast<int>(read_int64("Day of Week (0=Sun..6=Sat): ", 0, 6));
std::string start_t = read_time_24h("Start Time (HH:MM): ");
std::string end_t = read_time_24h("End Time   (HH:MM): ");
std::string eff_from = read_date_iso("Effective From (YYYY-MM-DD): ");
auto eff_until = read_optional_line("Effective Until (YYYY-MM-DD, Enter for ongoing): ");
if (eff_until && !is_valid_date_iso(*eff_until)) {
std::cout << "  [!] Invalid effective_until date format.\n";
return;
}
auto stmt = prepare(db,
"INSERT INTO schedule (patient_id, therapist_id, day_of_week, start_time, end_time, "
"effective_from, effective_until, created_by) VALUES (?, ?, ?, ?, ?, ?, ?, ?);");
sqlite3_bind_int64(stmt.get(), 1, pid);
sqlite3_bind_int64(stmt.get(), 2, tid);
sqlite3_bind_int(stmt.get(), 3, dow);
bind_text(stmt.get(), 4, start_t);
bind_text(stmt.get(), 5, end_t);
bind_text(stmt.get(), 6, eff_from);
bind_opt_text(stmt.get(), 7, eff_until);
sqlite3_bind_int64(stmt.get(), 8, session.user_id);
check_rc(sqlite3_step(stmt.get()), db, "reception_create_recurring_schedule");
std::cout << "Recurring schedule created (schedule_id = " << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void reception_deactivate_recurring_schedule() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.2] View / Deactivate Recurring Schedules ===\n";
auto pid_filter = read_optional_int64("Filter by Patient ID (Enter for all active schedules): ", 1, 1000000000);
std::string sql =
"SELECT s.schedule_id, p.first_name || ' ' || p.last_name, "
"       t.first_name || ' ' || t.last_name, s.day_of_week, s.start_time, s.end_time, "
"       s.effective_from, s.effective_until "
"FROM schedule s "
"JOIN patients p ON p.patient_id = s.patient_id "
"JOIN therapists t ON t.therapist_id = s.therapist_id "
"WHERE s.is_active = 1 ";
if (pid_filter) sql += "AND s.patient_id = ? ";
sql += "ORDER BY s.schedule_id DESC;";
auto stmt = prepare(db, sql);
if (pid_filter) sqlite3_bind_int64(stmt.get(), 1, *pid_filter);
const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
int dow = sqlite3_column_int(stmt.get(), 3);
std::cout << "Sched#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Patient: " << col_text(stmt.get(), 1)
<< " | PT: " << col_text(stmt.get(), 2)
<< " | " << days[dow % 7] << " " << col_text(stmt.get(), 4) << "-" << col_text(stmt.get(), 5)
<< " | " << col_text(stmt.get(), 6) << " -> " << col_text_or(stmt.get(), 7, "Ongoing") << "\n";
}
auto sid = read_optional_int64("Enter Schedule ID to deactivate (or Enter to cancel): ", 1, 1000000000);
if (!sid) return;
auto upd = prepare(db,
"UPDATE schedule SET is_active = 0, effective_until = COALESCE(effective_until, date('now', 'localtime')) "
"WHERE schedule_id = ?;");
sqlite3_bind_int64(upd.get(), 1, *sid);
check_rc(sqlite3_step(upd.get()), db, "reception_deactivate_recurring_schedule");
std::cout << (sqlite3_changes(db) > 0 ? "Schedule deactivated.\n" : "  [!] Schedule ID not found.\n");
});
}
void reception_generate_appointments_from_schedule() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== [2.3] Generate Appointments from Recurring Schedule ===\n";
int64_t sid = read_int64("Enter active Schedule ID: ", 1, 1000000000);
auto s_stmt = prepare(db,
"SELECT patient_id, therapist_id, day_of_week, start_time, end_time, effective_from, effective_until, is_active "
"FROM schedule WHERE schedule_id = ?;");
sqlite3_bind_int64(s_stmt.get(), 1, sid);
if (sqlite3_step(s_stmt.get()) != SQLITE_ROW || sqlite3_column_int(s_stmt.get(), 7) != 1) {
std::cout << "  [!] Schedule not found or inactive.\n";
return;
}
int64_t pid = sqlite3_column_int64(s_stmt.get(), 0);
int64_t tid = sqlite3_column_int64(s_stmt.get(), 1);
int target_dow = sqlite3_column_int(s_stmt.get(), 2);
std::string start_t = col_text(s_stmt.get(), 3);
std::string end_t = col_text(s_stmt.get(), 4);
std::string eff_from = col_text(s_stmt.get(), 5);
std::string eff_until = col_text_or(s_stmt.get(), 6, "9999-12-31");
std::string from_d = read_date_iso("Generate From Date (YYYY-MM-DD): ");
std::string to_d = read_date_iso("Generate To Date   (YYYY-MM-DD): ");
if (from_d > to_d) {
std::cout << "  [!] Start date must be <= end date.\n";
return;
}
DbTransaction tx(db);
auto gen = prepare(db,
"WITH RECURSIVE dates(d) AS ("
"  SELECT ? UNION ALL SELECT date(d, '+1 day') FROM dates WHERE d < ?"
") "
"INSERT OR IGNORE INTO appointments (schedule_id, patient_id, therapist_id, appointment_date, start_time, end_time, created_by) "
"SELECT ?, ?, ?, d, ?, ?, ? FROM dates "
"WHERE CAST(strftime('%w', d) AS INTEGER) = ? AND d >= ? AND d <= ?;");
bind_text(gen.get(), 1, from_d);
bind_text(gen.get(), 2, to_d);
sqlite3_bind_int64(gen.get(), 3, sid);
sqlite3_bind_int64(gen.get(), 4, pid);
sqlite3_bind_int64(gen.get(), 5, tid);
bind_text(gen.get(), 6, start_t);
bind_text(gen.get(), 7, end_t);
sqlite3_bind_int64(gen.get(), 8, session.user_id);
sqlite3_bind_int(gen.get(), 9, target_dow);
bind_text(gen.get(), 10, eff_from);
bind_text(gen.get(), 11, eff_until);
check_rc(sqlite3_step(gen.get()), db, "reception_generate_appointments_from_schedule");
int count = sqlite3_changes(db);
tx.commit();
std::cout << "Generated " << count << " appointment(s) (existing dates skipped).\n";
});
}
void reception_book_adhoc_appointment() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== [2.4] Book Ad-Hoc / Walk-In Appointment ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
print_active_therapists(db);
int64_t tid = read_int64("Select Therapist ID: ", 1, 1000000000);
std::string date_str = read_date_iso("Appointment Date (YYYY-MM-DD): ");
std::string start_t = read_time_24h("Start Time (HH:MM): ");
std::string end_t = read_time_24h("End Time   (HH:MM): ");
auto notes = read_optional_line("Notes (optional): ");
auto stmt = prepare(db,
"INSERT INTO appointments (schedule_id, patient_id, therapist_id, appointment_date, "
"start_time, end_time, notes, created_by) VALUES (NULL, ?, ?, ?, ?, ?, ?, ?);");
sqlite3_bind_int64(stmt.get(), 1, pid);
sqlite3_bind_int64(stmt.get(), 2, tid);
bind_text(stmt.get(), 3, date_str);
bind_text(stmt.get(), 4, start_t);
bind_text(stmt.get(), 5, end_t);
bind_opt_text(stmt.get(), 6, notes);
sqlite3_bind_int64(stmt.get(), 7, session.user_id);
check_rc(sqlite3_step(stmt.get()), db, "reception_book_adhoc_appointment");
std::cout << "Ad-hoc appointment booked (appointment_id = " << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void reception_view_daily_clinic_schedule() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.5] View Daily Clinic Schedule ===\n";
std::string today = today_iso_local();
auto date_in = read_optional_line("Date (YYYY-MM-DD, Enter for today [" + today + "]): ");
std::string target_date = date_in.value_or(today);
if (!is_valid_date_iso(target_date)) {
std::cout << "  [!] Invalid date format.\n";
return;
}
auto tid_filter = read_optional_int64("Filter by Therapist ID (Enter for all): ", 1, 1000000000);
std::string sql =
"SELECT a.appointment_id, a.start_time, a.end_time, "
"       p.first_name || ' ' || p.last_name, "
"       t.first_name || ' ' || t.last_name, "
"       CASE WHEN a.schedule_id IS NULL THEN 'Ad-Hoc' ELSE 'Scheduled' END, "
"       a.status "
"FROM appointments a "
"JOIN patients p ON p.patient_id = a.patient_id "
"JOIN therapists t ON t.therapist_id = a.therapist_id "
"WHERE a.appointment_date = ? ";
if (tid_filter) sql += "AND a.therapist_id = ? ";
sql += "ORDER BY a.start_time;";
auto stmt = prepare(db, sql);
bind_text(stmt.get(), 1, target_date);
if (tid_filter) sqlite3_bind_int64(stmt.get(), 2, *tid_filter);
std::cout << "\nSchedule for " << target_date << ":\n";
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Appt#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1) << "-" << col_text(stmt.get(), 2)
<< " | Patient: " << col_text(stmt.get(), 3)
<< " | PT: " << col_text(stmt.get(), 4)
<< " | [" << col_text(stmt.get(), 5) << "]"
<< " | Status: " << col_text(stmt.get(), 6) << "\n";
}
});
}
void reception_update_appointment_status_or_time() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== [2.6] Update Appointment Status / Time ===\n";
int64_t aid = read_int64("Enter Appointment ID: ", 1, 1000000000);
std::cout << "Action: [1] Mark Cancelled  [2] Mark No-Show  [3] Reschedule Date/Time\n";
int64_t ch = read_int64("Choice: ", 1, 3);
if (ch == 1 || ch == 2) {
std::string st = (ch == 1) ? "cancelled" : "no_show";
auto stmt = prepare(db, "UPDATE appointments SET status = ? WHERE appointment_id = ?;");
bind_text(stmt.get(), 1, st);
sqlite3_bind_int64(stmt.get(), 2, aid);
check_rc(sqlite3_step(stmt.get()), db, "reception_update_appointment_status");
std::cout << (sqlite3_changes(db) > 0 ? "Status updated.\n" : "  [!] Appointment ID not found.\n");
} else {
std::string nd = read_date_iso("New Date (YYYY-MM-DD): ");
std::string ns = read_time_24h("New Start Time (HH:MM): ");
std::string ne = read_time_24h("New End Time   (HH:MM): ");
auto stmt = prepare(db,
"UPDATE appointments SET appointment_date = ?, start_time = ?, end_time = ? WHERE appointment_id = ?;");
bind_text(stmt.get(), 1, nd);
bind_text(stmt.get(), 2, ns);
bind_text(stmt.get(), 3, ne);
sqlite3_bind_int64(stmt.get(), 4, aid);
check_rc(sqlite3_step(stmt.get()), db, "reception_reschedule_appointment");
std::cout << (sqlite3_changes(db) > 0 ? "Appointment rescheduled.\n" : "  [!] Appointment ID not found.\n");
}
});
}
void reception_view_patient_transaction_history() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext&) {
std::cout << "\n=== View Full Patient Transaction History ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto bal = prepare(db,
"SELECT COALESCE(SUM(CASE transaction_type "
"  WHEN 'invoice' THEN amount_cents WHEN 'refund' THEN amount_cents "
"  WHEN 'void' THEN -amount_cents WHEN 'payment' THEN -amount_cents END), 0) "
"FROM transactions WHERE patient_id = ?;");
sqlite3_bind_int64(bal.get(), 1, pid);
sqlite3_step(bal.get());
std::cout << "Current Net Balance Due: " << format_cents(sqlite3_column_int64(bal.get(), 0)) << "\n\n";
auto stmt = prepare(db,
"SELECT tx.transaction_id, tx.transaction_date, tx.transaction_type, "
"       tx.reference_transaction_id, tx.payment_method, tx.reference_code, "
"       tx.amount_cents, tx.notes, u.username "
"FROM transactions tx JOIN users u ON u.user_id = tx.recorded_by "
"WHERE tx.patient_id = ? ORDER BY tx.transaction_id;");
sqlite3_bind_int64(stmt.get(), 1, pid);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::string ref_tx = (sqlite3_column_type(stmt.get(), 3) == SQLITE_NULL)
? "-" : ("TX#" + std::to_string(sqlite3_column_int64(stmt.get(), 3)));
std::cout << "TX#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1)
<< " | " << col_text(stmt.get(), 2)
<< " | Ref: " << ref_tx
<< " | Method: " << col_text_or(stmt.get(), 4)
<< " | FT: " << col_text_or(stmt.get(), 5)
<< " | Amt: " << format_cents(sqlite3_column_int64(stmt.get(), 6))
<< " | By: " << col_text(stmt.get(), 8)
<< " | Note: " << col_text_or(stmt.get(), 7) << "\n";
}
});
}
void reception_issue_invoice() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== Issue New Invoice ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto a_stmt = prepare(db,
"SELECT appointment_id, appointment_date, start_time, status "
"FROM appointments WHERE patient_id = ? ORDER BY appointment_date DESC LIMIT 10;");
sqlite3_bind_int64(a_stmt.get(), 1, pid);
std::cout << "Recent Appointments:\n";
while (sqlite3_step(a_stmt.get()) == SQLITE_ROW) {
std::cout << "  Appt#" << sqlite3_column_int64(a_stmt.get(), 0)
<< " | " << col_text(a_stmt.get(), 1) << " " << col_text(a_stmt.get(), 2)
<< " (" << col_text(a_stmt.get(), 3) << ")\n";
}
auto appt_id = read_optional_int64("Link Appointment ID (Enter to skip): ", 1, 1000000000);
int64_t amount_cents = read_money_cents("Invoice Amount: ");
auto notes = read_optional_line("Description / Notes (optional): ");
if (!confirm_action("Issue invoice for " + format_cents(amount_cents) + "?")) return;
auto stmt = prepare(db,
"INSERT INTO transactions (patient_id, appointment_id, reference_transaction_id, "
"transaction_type, amount_cents, payment_method, reference_code, notes, recorded_by) "
"VALUES (?, ?, NULL, 'invoice', ?, NULL, NULL, ?, ?);");
sqlite3_bind_int64(stmt.get(), 1, pid);
bind_opt_int64(stmt.get(), 2, appt_id);
sqlite3_bind_int64(stmt.get(), 3, amount_cents);
bind_opt_text(stmt.get(), 4, notes);
sqlite3_bind_int64(stmt.get(), 5, session.user_id);
check_rc(sqlite3_step(stmt.get()), db, "reception_issue_invoice");
std::cout << "Invoice issued (TX#" << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void reception_record_payment() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== Record Payment ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto inv_stmt = prepare(db,
"SELECT inv.transaction_id, inv.transaction_date, inv.amount_cents, "
"  inv.amount_cents "
"  - COALESCE((SELECT SUM(v.amount_cents) FROM transactions v WHERE v.reference_transaction_id = inv.transaction_id AND v.transaction_type = 'void'), 0) "
"  - COALESCE((SELECT SUM(p.amount_cents) FROM transactions p WHERE p.reference_transaction_id = inv.transaction_id AND p.transaction_type = 'payment'), 0) "
"  + COALESCE((SELECT SUM(r.amount_cents) FROM transactions r JOIN transactions p ON r.reference_transaction_id = p.transaction_id "
"              WHERE p.reference_transaction_id = inv.transaction_id AND r.transaction_type = 'refund'), 0) AS remaining "
"FROM transactions inv "
"WHERE inv.patient_id = ? AND inv.transaction_type = 'invoice' "
"HAVING remaining > 0 ORDER BY inv.transaction_id;");
sqlite3_bind_int64(inv_stmt.get(), 1, pid);
std::cout << "Open Invoices:\n";
bool any = false;
while (sqlite3_step(inv_stmt.get()) == SQLITE_ROW) {
any = true;
std::cout << "  Invoice TX#" << sqlite3_column_int64(inv_stmt.get(), 0)
<< " | Date: " << col_text(inv_stmt.get(), 1)
<< " | Original: " << format_cents(sqlite3_column_int64(inv_stmt.get(), 2))
<< " | Remaining: " << format_cents(sqlite3_column_int64(inv_stmt.get(), 3)) << "\n";
}
if (!any) {
std::cout << "  No open invoices found.\n";
return;
}
int64_t inv_id = read_int64("Enter Invoice TX# to pay: ", 1, 1000000000);
auto chk = prepare(db,
"SELECT inv.amount_cents "
"  - COALESCE((SELECT SUM(v.amount_cents) FROM transactions v WHERE v.reference_transaction_id = inv.transaction_id AND v.transaction_type = 'void'), 0) "
"  - COALESCE((SELECT SUM(p.amount_cents) FROM transactions p WHERE p.reference_transaction_id = inv.transaction_id AND p.transaction_type = 'payment'), 0) "
"  + COALESCE((SELECT SUM(r.amount_cents) FROM transactions r JOIN transactions p ON r.reference_transaction_id = p.transaction_id "
"              WHERE p.reference_transaction_id = inv.transaction_id AND r.transaction_type = 'refund'), 0) "
"FROM transactions inv WHERE inv.transaction_id = ? AND inv.patient_id = ? AND inv.transaction_type = 'invoice';");
sqlite3_bind_int64(chk.get(), 1, inv_id);
sqlite3_bind_int64(chk.get(), 2, pid);
if (sqlite3_step(chk.get()) != SQLITE_ROW) {
std::cout << "  [!] Invalid Invoice TX#.\n";
return;
}
int64_t rem = sqlite3_column_int64(chk.get(), 0);
if (rem <= 0) {
std::cout << "  [!] Invoice is already paid or voided.\n";
return;
}
int64_t pay_cents = read_money_cents("Payment Amount (Max " + format_cents(rem) + "): ", rem);
std::cout << "Payment Method: [1] Cash  [2] CBE Bank\n";
int64_t m = read_int64("Choice: ", 1, 2);
std::string method = (m == 1) ? "cash" : "cbe_bank";
std::optional<std::string> ft_ref;
if (m == 2) ft_ref = read_required_line("CBE FT Reference Code: ");
auto notes = read_optional_line("Notes (optional): ");
if (!confirm_action("Record " + method + " payment of " + format_cents(pay_cents) + "?")) return;
auto ins = prepare(db,
"INSERT INTO transactions (patient_id, appointment_id, reference_transaction_id, "
"transaction_type, amount_cents, payment_method, reference_code, notes, recorded_by) "
"VALUES (?, NULL, ?, 'payment', ?, ?, ?, ?, ?);");
sqlite3_bind_int64(ins.get(), 1, pid);
sqlite3_bind_int64(ins.get(), 2, inv_id);
sqlite3_bind_int64(ins.get(), 3, pay_cents);
bind_text(ins.get(), 4, method);
bind_opt_text(ins.get(), 5, ft_ref);
bind_opt_text(ins.get(), 6, notes);
sqlite3_bind_int64(ins.get(), 7, session.user_id);
check_rc(sqlite3_step(ins.get()), db, "reception_record_payment");
std::cout << "Payment recorded (TX#" << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void reception_void_unpaid_invoice() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== Void an Unpaid Invoice ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto stmt = prepare(db,
"SELECT inv.transaction_id, inv.transaction_date, inv.amount_cents, inv.notes "
"FROM transactions inv "
"WHERE inv.patient_id = ? AND inv.transaction_type = 'invoice' "
"  AND NOT EXISTS (SELECT 1 FROM transactions v WHERE v.reference_transaction_id = inv.transaction_id AND v.transaction_type = 'void') "
"  AND NOT EXISTS (SELECT 1 FROM transactions p WHERE p.reference_transaction_id = inv.transaction_id AND p.transaction_type = 'payment') "
"ORDER BY inv.transaction_id;");
sqlite3_bind_int64(stmt.get(), 1, pid);
std::cout << "Voidable Unpaid Invoices:\n";
bool any = false;
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
any = true;
std::cout << "  Invoice TX#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Date: " << col_text(stmt.get(), 1)
<< " | Amount: " << format_cents(sqlite3_column_int64(stmt.get(), 2))
<< " | Note: " << col_text_or(stmt.get(), 3) << "\n";
}
if (!any) {
std::cout << "  No unpaid, unvoided invoices available.\n";
return;
}
int64_t inv_id = read_int64("Enter Invoice TX# to void: ", 1, 1000000000);
auto chk = prepare(db,
"SELECT amount_cents FROM transactions inv "
"WHERE inv.transaction_id = ? AND inv.patient_id = ? AND inv.transaction_type = 'invoice' "
"  AND NOT EXISTS (SELECT 1 FROM transactions v WHERE v.reference_transaction_id = inv.transaction_id AND v.transaction_type = 'void') "
"  AND NOT EXISTS (SELECT 1 FROM transactions p WHERE p.reference_transaction_id = inv.transaction_id AND p.transaction_type = 'payment');");
sqlite3_bind_int64(chk.get(), 1, inv_id);
sqlite3_bind_int64(chk.get(), 2, pid);
if (sqlite3_step(chk.get()) != SQLITE_ROW) {
std::cout << "  [!] Invoice cannot be voided (invalid ID or already has payments).\n";
return;
}
int64_t inv_cents = sqlite3_column_int64(chk.get(), 0);
std::string reason = read_required_line("Reason for Void (required): ");
if (!confirm_action("Void Invoice TX#" + std::to_string(inv_id) + " (" + format_cents(inv_cents) + ")?")) return;
auto ins = prepare(db,
"INSERT INTO transactions (patient_id, appointment_id, reference_transaction_id, "
"transaction_type, amount_cents, payment_method, reference_code, notes, recorded_by) "
"VALUES (?, NULL, ?, 'void', ?, NULL, NULL, ?, ?);");
sqlite3_bind_int64(ins.get(), 1, pid);
sqlite3_bind_int64(ins.get(), 2, inv_id);
sqlite3_bind_int64(ins.get(), 3, inv_cents);
bind_text(ins.get(), 4, reason);
sqlite3_bind_int64(ins.get(), 5, session.user_id);
check_rc(sqlite3_step(ins.get()), db, "reception_void_unpaid_invoice");
std::cout << "Invoice voided (TX#" << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void reception_issue_refund() {
run_guarded(UserRole::Receptionist, [](sqlite3* db, const SessionContext& session) {
std::cout << "\n=== Issue Refund Against a Payment ===\n";
int64_t pid = prompt_and_verify_patient_reception(db);
auto stmt = prepare(db,
"SELECT p.transaction_id, p.transaction_date, p.payment_method, p.reference_code, p.amount_cents, "
"  p.amount_cents - COALESCE((SELECT SUM(r.amount_cents) FROM transactions r WHERE r.reference_transaction_id = p.transaction_id AND r.transaction_type = 'refund'), 0) AS refundable "
"FROM transactions p "
"WHERE p.patient_id = ? AND p.transaction_type = 'payment' "
"HAVING refundable > 0 ORDER BY p.transaction_id;");
sqlite3_bind_int64(stmt.get(), 1, pid);
std::cout << "Refundable Payments:\n";
bool any = false;
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
any = true;
std::cout << "  Payment TX#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Date: " << col_text(stmt.get(), 1)
<< " | Method: " << col_text(stmt.get(), 2)
<< " | FT: " << col_text_or(stmt.get(), 3)
<< " | Paid: " << format_cents(sqlite3_column_int64(stmt.get(), 4))
<< " | Refundable: " << format_cents(sqlite3_column_int64(stmt.get(), 5)) << "\n";
}
if (!any) {
std::cout << "  No refundable payments found.\n";
return;
}
int64_t pay_id = read_int64("Enter Payment TX# to refund: ", 1, 1000000000);
auto chk = prepare(db,
"SELECT p.amount_cents - COALESCE((SELECT SUM(r.amount_cents) FROM transactions r WHERE r.reference_transaction_id = p.transaction_id AND r.transaction_type = 'refund'), 0) "
"FROM transactions p WHERE p.transaction_id = ? AND p.patient_id = ? AND p.transaction_type = 'payment';");
sqlite3_bind_int64(chk.get(), 1, pay_id);
sqlite3_bind_int64(chk.get(), 2, pid);
if (sqlite3_step(chk.get()) != SQLITE_ROW) {
std::cout << "  [!] Invalid Payment TX#.\n";
return;
}
int64_t refundable = sqlite3_column_int64(chk.get(), 0);
if (refundable <= 0) {
std::cout << "  [!] Payment already fully refunded.\n";
return;
}
int64_t ref_cents = read_money_cents("Refund Amount (Max " + format_cents(refundable) + "): ", refundable);
std::cout << "Refund Method: [1] Cash  [2] CBE Bank\n";
int64_t m = read_int64("Choice: ", 1, 2);
std::string method = (m == 1) ? "cash" : "cbe_bank";
std::optional<std::string> ft_ref;
if (m == 2) ft_ref = read_required_line("CBE Refund FT Reference Code: ");
std::string reason = read_required_line("Reason for Refund (required): ");
if (!confirm_action("Issue " + method + " refund of " + format_cents(ref_cents) + "?")) return;
auto ins = prepare(db,
"INSERT INTO transactions (patient_id, appointment_id, reference_transaction_id, "
"transaction_type, amount_cents, payment_method, reference_code, notes, recorded_by) "
"VALUES (?, NULL, ?, 'refund', ?, ?, ?, ?, ?);");
sqlite3_bind_int64(ins.get(), 1, pid);
sqlite3_bind_int64(ins.get(), 2, pay_id);
sqlite3_bind_int64(ins.get(), 3, ref_cents);
bind_text(ins.get(), 4, method);
bind_opt_text(ins.get(), 5, ft_ref);
bind_text(ins.get(), 6, reason);
sqlite3_bind_int64(ins.get(), 7, session.user_id);
check_rc(sqlite3_step(ins.get()), db, "reception_issue_refund");
std::cout << "Refund recorded (TX#" << sqlite3_last_insert_rowid(db) << ").\n";
});
}
// ============================================================================
// THERAPIST END-NODE ACTIONS
// ============================================================================
void therapist_view_todays_appointments() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::string today = today_iso_local();
auto stmt = prepare(db,
"SELECT a.appointment_id, a.start_time, a.end_time, p.patient_id, "
"       p.first_name || ' ' || p.last_name, a.status, "
"       CASE WHEN tl.log_id IS NOT NULL THEN 'Logged' ELSE 'Pending' END "
"FROM appointments a "
"JOIN patients p ON p.patient_id = a.patient_id "
"LEFT JOIN treatment_logs tl ON tl.appointment_id = a.appointment_id "
"WHERE a.therapist_id = ? AND a.appointment_date = ? ORDER BY a.start_time;");
sqlite3_bind_int64(stmt.get(), 1, tid);
bind_text(stmt.get(), 2, today);
std::cout << "\n=== [1.1] My Appointments Today (" << today << ") ===\n";
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Appt#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1) << "-" << col_text(stmt.get(), 2)
<< " | Patient [" << sqlite3_column_int64(stmt.get(), 3) << "] " << col_text(stmt.get(), 4)
<< " | Status: " << col_text(stmt.get(), 5)
<< " | Note: " << col_text(stmt.get(), 6) << "\n";
}
});
}
void therapist_view_appointments_by_date_range() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== [1.2] My Appointments by Date Range ===\n";
std::string start_d = read_date_iso("Start Date (YYYY-MM-DD): ");
std::string end_d = read_date_iso("End Date   (YYYY-MM-DD): ");
auto stmt = prepare(db,
"SELECT a.appointment_id, a.appointment_date, a.start_time, a.end_time, "
"       p.patient_id, p.first_name || ' ' || p.last_name, a.status "
"FROM appointments a JOIN patients p ON p.patient_id = a.patient_id "
"WHERE a.therapist_id = ? AND a.appointment_date BETWEEN ? AND ? "
"ORDER BY a.appointment_date, a.start_time;");
sqlite3_bind_int64(stmt.get(), 1, tid);
bind_text(stmt.get(), 2, start_d);
bind_text(stmt.get(), 3, end_d);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Appt#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << col_text(stmt.get(), 1) << " " << col_text(stmt.get(), 2) << "-" << col_text(stmt.get(), 3)
<< " | Patient [" << sqlite3_column_int64(stmt.get(), 4) << "] " << col_text(stmt.get(), 5)
<< " | Status: " << col_text(stmt.get(), 6) << "\n";
}
});
}
void therapist_view_recurring_schedule_slots() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== [1.3] My Recurring Weekly Patient Slots ===\n";
auto stmt = prepare(db,
"SELECT s.schedule_id, s.day_of_week, s.start_time, s.end_time, "
"       p.patient_id, p.first_name || ' ' || p.last_name, s.effective_from, s.effective_until "
"FROM schedule s JOIN patients p ON p.patient_id = s.patient_id "
"WHERE s.therapist_id = ? AND s.is_active = 1 ORDER BY s.day_of_week, s.start_time;");
sqlite3_bind_int64(stmt.get(), 1, tid);
const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
int dow = sqlite3_column_int(stmt.get(), 1);
std::cout << "Sched#" << sqlite3_column_int64(stmt.get(), 0)
<< " | " << days[dow % 7] << " " << col_text(stmt.get(), 2) << "-" << col_text(stmt.get(), 3)
<< " | Patient [" << sqlite3_column_int64(stmt.get(), 4) << "] " << col_text(stmt.get(), 5)
<< " | " << col_text(stmt.get(), 6) << " -> " << col_text_or(stmt.get(), 7, "Ongoing") << "\n";
}
});
}
void therapist_view_patient_demographics_and_history() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== Patient Demographics & Medical History ===\n";
int64_t pid = prompt_and_verify_patient_therapist(db, tid);
auto mh = prepare(db,
"SELECT chronic_conditions, allergies, current_medications, past_surgeries, contraindications, updated_at "
"FROM medical_histories WHERE patient_id = ?;");
sqlite3_bind_int64(mh.get(), 1, pid);
if (sqlite3_step(mh.get()) == SQLITE_ROW) {
std::cout << "\n*** CLINICAL ALERTS (Updated: " << col_text(mh.get(), 5) << ") ***\n"
<< "  CONTRAINDICATIONS : " << col_text_or(mh.get(), 4, "None reported") << "\n"
<< "  ALLERGIES         : " << col_text_or(mh.get(), 1, "None reported") << "\n"
<< "  Chronic Conditions: " << col_text_or(mh.get(), 0) << "\n"
<< "  Medications       : " << col_text_or(mh.get(), 2) << "\n"
<< "  Past Surgeries    : " << col_text_or(mh.get(), 3) << "\n";
} else {
std::cout << "\nNo baseline medical history on file.\n";
}
auto p = prepare(db,
"SELECT first_name, last_name, date_of_birth, gender, phone, emergency_contact_name, emergency_contact_phone "
"FROM patients WHERE patient_id = ?;");
sqlite3_bind_int64(p.get(), 1, pid);
sqlite3_step(p.get());
std::cout << "\n--- Demographics ---\n"
<< "  Name             : " << col_text(p.get(), 0) << " " << col_text(p.get(), 1) << "\n"
<< "  DOB / Gender     : " << col_text(p.get(), 2) << " / " << col_text(p.get(), 3) << "\n"
<< "  Phone            : " << col_text(p.get(), 4) << "\n"
<< "  Emergency Contact: " << col_text(p.get(), 5) << " (" << col_text(p.get(), 6) << ")\n";
});
}
void therapist_view_patient_initial_assessments() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== Patient Initial Assessments History ===\n";
int64_t pid = prompt_and_verify_patient_therapist(db, tid);
auto stmt = prepare(db,
"SELECT ia.assessment_id, ia.assessed_at, t.first_name || ' ' || t.last_name, "
"       ia.chief_complaint, ia.clinical_diagnosis, ia.baseline_pain_score, "
"       ia.mobility_findings, ia.rehab_goals, ia.recommended_sessions "
"FROM initial_assessments ia JOIN therapists t ON t.therapist_id = ia.therapist_id "
"WHERE ia.patient_id = ? ORDER BY ia.assessment_id DESC;");
sqlite3_bind_int64(stmt.get(), 1, pid);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "\nAssessment#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Date: " << col_text(stmt.get(), 1)
<< " | By: " << col_text(stmt.get(), 2) << "\n"
<< "  Complaint  : " << col_text(stmt.get(), 3) << "\n"
<< "  Diagnosis  : " << col_text(stmt.get(), 4)
<< " (Baseline Pain: " << sqlite3_column_int(stmt.get(), 5) << "/10)\n"
<< "  Mobility   : " << col_text(stmt.get(), 6) << "\n"
<< "  Rehab Goals: " << col_text(stmt.get(), 7)
<< " | Rec. Sessions: " << col_text_or(stmt.get(), 8) << "\n";
}
});
}
void therapist_view_patient_treatment_logs() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== Patient Chronological Treatment Logs ===\n";
int64_t pid = prompt_and_verify_patient_therapist(db, tid);
auto stmt = prepare(db,
"SELECT tl.log_id, a.appointment_date, t.first_name || ' ' || t.last_name, "
"       tl.assessment_id, tl.pain_score_before, tl.pain_score_after, "
"       tl.subjective_notes, tl.exercises_performed, tl.progress_summary "
"FROM treatment_logs tl "
"JOIN appointments a ON a.appointment_id = tl.appointment_id "
"JOIN therapists t ON t.therapist_id = tl.therapist_id "
"WHERE a.patient_id = ? ORDER BY a.appointment_date DESC, tl.log_id DESC;");
sqlite3_bind_int64(stmt.get(), 1, pid);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "\nLog#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Date: " << col_text(stmt.get(), 1)
<< " | PT: " << col_text(stmt.get(), 2)
<< " | Plan#" << sqlite3_column_int64(stmt.get(), 3)
<< " | Pain: " << col_text_or(stmt.get(), 4) << " -> " << col_text_or(stmt.get(), 5) << "\n"
<< "  Subjective: " << col_text(stmt.get(), 6) << "\n"
<< "  Exercises : " << col_text(stmt.get(), 7) << "\n"
<< "  Progress  : " << col_text(stmt.get(), 8) << "\n";
}
});
}
void therapist_record_initial_assessment() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== [3.1] Record Initial Assessment ===\n";
int64_t pid = prompt_and_verify_patient_therapist(db, tid);
std::string complaint = read_required_line("Chief Complaint: ");
std::string diagnosis = read_required_line("Clinical Diagnosis: ");
int pain = static_cast<int>(read_int64("Baseline Pain Score (0-10): ", 0, 10));
std::string mobility = read_required_line("Mobility Findings: ");
std::string goals = read_required_line("Rehabilitation Goals: ");
auto rec_sessions = read_optional_int64("Recommended Sessions (Enter to skip): ", 1, 500);
auto stmt = prepare(db,
"INSERT INTO initial_assessments (patient_id, therapist_id, chief_complaint, clinical_diagnosis, "
"baseline_pain_score, mobility_findings, rehab_goals, recommended_sessions) "
"VALUES (?, ?, ?, ?, ?, ?, ?, ?);");
sqlite3_bind_int64(stmt.get(), 1, pid);
sqlite3_bind_int64(stmt.get(), 2, tid);
bind_text(stmt.get(), 3, complaint);
bind_text(stmt.get(), 4, diagnosis);
sqlite3_bind_int(stmt.get(), 5, pain);
bind_text(stmt.get(), 6, mobility);
bind_text(stmt.get(), 7, goals);
if (rec_sessions) sqlite3_bind_int(stmt.get(), 8, static_cast<int>(*rec_sessions));
else sqlite3_bind_null(stmt.get(), 8);
check_rc(sqlite3_step(stmt.get()), db, "therapist_record_initial_assessment");
std::cout << "Initial assessment saved (assessment_id = " << sqlite3_last_insert_rowid(db) << ").\n";
});
}
void therapist_complete_appointment_and_log_treatment() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== [3.2] Complete Appointment & Log Session ===\n";
auto list_a = prepare(db,
"SELECT a.appointment_id, a.appointment_date, a.start_time, p.patient_id, p.first_name || ' ' || p.last_name "
"FROM appointments a JOIN patients p ON p.patient_id = a.patient_id "
"WHERE a.therapist_id = ? AND a.status IN ('scheduled', 'completed') "
"  AND NOT EXISTS (SELECT 1 FROM treatment_logs tl WHERE tl.appointment_id = a.appointment_id) "
"ORDER BY a.appointment_date DESC, a.start_time LIMIT 25;");
sqlite3_bind_int64(list_a.get(), 1, tid);
std::cout << "Pending Unlogged Appointments:\n";
while (sqlite3_step(list_a.get()) == SQLITE_ROW) {
std::cout << "  Appt#" << sqlite3_column_int64(list_a.get(), 0)
<< " | " << col_text(list_a.get(), 1) << " " << col_text(list_a.get(), 2)
<< " | Patient [" << sqlite3_column_int64(list_a.get(), 3) << "] " << col_text(list_a.get(), 4) << "\n";
}
int64_t aid = read_int64("Enter Appointment ID to log: ", 1, 1000000000);
auto a_chk = prepare(db,
"SELECT a.patient_id, p.first_name || ' ' || p.last_name, a.status, "
"       (SELECT COUNT(*) FROM treatment_logs tl WHERE tl.appointment_id = a.appointment_id) "
"FROM appointments a JOIN patients p ON p.patient_id = a.patient_id "
"WHERE a.appointment_id = ? AND a.therapist_id = ?;");
sqlite3_bind_int64(a_chk.get(), 1, aid);
sqlite3_bind_int64(a_chk.get(), 2, tid);
if (sqlite3_step(a_chk.get()) != SQLITE_ROW) {
throw std::runtime_error("Appointment not found or not assigned to you.");
}
int64_t pid = sqlite3_column_int64(a_chk.get(), 0);
std::string pname = col_text(a_chk.get(), 1);
std::string st = col_text(a_chk.get(), 2);
if (sqlite3_column_int(a_chk.get(), 3) > 0 || st == "cancelled" || st == "no_show") {
std::cout << "  [!] Appointment is already logged or cancelled/no-show.\n";
return;
}
std::cout << "Patient: [" << pid << "] " << pname << "\n";
auto ia_list = prepare(db,
"SELECT assessment_id, assessed_at, clinical_diagnosis, rehab_goals "
"FROM initial_assessments WHERE patient_id = ? ORDER BY assessment_id DESC;");
sqlite3_bind_int64(ia_list.get(), 1, pid);
std::cout << "Available Initial Assessments:\n";
bool has_ia = false;
while (sqlite3_step(ia_list.get()) == SQLITE_ROW) {
has_ia = true;
std::cout << "  Assessment#" << sqlite3_column_int64(ia_list.get(), 0)
<< " (" << col_text(ia_list.get(), 1) << "): "
<< col_text(ia_list.get(), 2) << " -> " << col_text(ia_list.get(), 3) << "\n";
}
if (!has_ia) {
std::cout << "  [!] Patient has no initial assessment. Complete [3.1] first.\n";
return;
}
int64_t ia_id = read_int64("Link to Initial Assessment ID: ", 1, 1000000000);
auto ia_chk = prepare(db, "SELECT 1 FROM initial_assessments WHERE assessment_id = ? AND patient_id = ?;");
sqlite3_bind_int64(ia_chk.get(), 1, ia_id);
sqlite3_bind_int64(ia_chk.get(), 2, pid);
if (sqlite3_step(ia_chk.get()) != SQLITE_ROW) {
std::cout << "  [!] Assessment ID does not belong to this patient.\n";
return;
}
std::string subj = read_required_line("Subjective Notes: ");
std::string ex = read_required_line("Exercises Performed: ");
auto p_before = read_optional_int64("Pain Score Before (0-10, Enter to skip): ", 0, 10);
auto p_after = read_optional_int64("Pain Score After  (0-10, Enter to skip): ", 0, 10);
std::string progress = read_required_line("Progress Summary: ");
if (!confirm_action("Save treatment log and mark Appointment #" + std::to_string(aid) + " completed?")) return;
DbTransaction tx(db);
auto log_ins = prepare(db,
"INSERT INTO treatment_logs (appointment_id, assessment_id, therapist_id, subjective_notes, "
"exercises_performed, pain_score_before, pain_score_after, progress_summary) "
"VALUES (?, ?, ?, ?, ?, ?, ?, ?);");
sqlite3_bind_int64(log_ins.get(), 1, aid);
sqlite3_bind_int64(log_ins.get(), 2, ia_id);
sqlite3_bind_int64(log_ins.get(), 3, tid);
bind_text(log_ins.get(), 4, subj);
bind_text(log_ins.get(), 5, ex);
if (p_before) sqlite3_bind_int(log_ins.get(), 6, static_cast<int>(*p_before));
else sqlite3_bind_null(log_ins.get(), 6);
if (p_after) sqlite3_bind_int(log_ins.get(), 7, static_cast<int>(*p_after));
else sqlite3_bind_null(log_ins.get(), 7);
bind_text(log_ins.get(), 8, progress);
check_rc(sqlite3_step(log_ins.get()), db, "insert_treatment_log");
int64_t log_id = sqlite3_last_insert_rowid(db);
auto appt_upd = prepare(db, "UPDATE appointments SET status = 'completed' WHERE appointment_id = ?;");
sqlite3_bind_int64(appt_upd.get(), 1, aid);
check_rc(sqlite3_step(appt_upd.get()), db, "complete_appointment");
tx.commit();
std::cout << "Treatment log saved (log_id = " << log_id << ") and appointment marked completed.\n";
});
}
void therapist_view_recent_treatment_logs() {
run_guarded(UserRole::Therapist, [](sqlite3* db, const SessionContext& session) {
int64_t tid = *session.therapist_id;
std::cout << "\n=== [3.3] My Recent Treatment Logs ===\n";
auto stmt = prepare(db,
"SELECT tl.log_id, a.appointment_date, p.first_name || ' ' || p.last_name, "
"       tl.pain_score_before, tl.pain_score_after, tl.progress_summary "
"FROM treatment_logs tl "
"JOIN appointments a ON a.appointment_id = tl.appointment_id "
"JOIN patients p ON p.patient_id = a.patient_id "
"WHERE tl.therapist_id = ? ORDER BY tl.log_id DESC LIMIT 20;");
sqlite3_bind_int64(stmt.get(), 1, tid);
while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
std::cout << "Log#" << sqlite3_column_int64(stmt.get(), 0)
<< " | Date: " << col_text(stmt.get(), 1)
<< " | Patient: " << col_text(stmt.get(), 2)
<< " | Pain: " << col_text_or(stmt.get(), 3) << " -> " << col_text_or(stmt.get(), 4)
<< " | Summary: " << col_text(stmt.get(), 5) << "\n";
}
});
}
} // namespace pmis