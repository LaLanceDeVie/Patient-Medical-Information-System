#pragma once

#include <cstdint>
#include <optional>
#include "sqlite3mc_amalgamation.h"
#include <string>

namespace pmis {

enum class UserRole { Admin, Receptionist, Therapist };

struct SessionContext {
    int64_t user_id = 0;
    std::string username;
    UserRole role = UserRole::Receptionist;
    std::optional<int64_t> therapist_id;
};

void bind_database(sqlite3* db);
bool login_portal(UserRole expected_portal, const std::string& username, const std::string& password_hash);
void logout_session();
std::optional<SessionContext> get_current_session();

// ============================================================================
// ADMIN END-NODE ACTIONS (12 Standalone void() Functions)
// ============================================================================
void admin_create_user();
void admin_link_therapist_to_user();
void admin_view_all_users();
void admin_toggle_user_active();
void admin_reset_user_password();

void admin_register_therapist();
void admin_edit_therapist();
void admin_toggle_therapist_active();

void admin_report_revenue_summary();
void admin_audit_cbe_reference();
void admin_audit_voids_and_refunds();
void admin_report_outstanding_balances();

// ============================================================================
// RECEPTIONIST END-NODE ACTIONS (14 Standalone void() Functions)
// ============================================================================
void reception_register_patient();
void reception_edit_patient_demographics();
void reception_update_medical_history();

void reception_create_recurring_schedule();
void reception_deactivate_recurring_schedule();
void reception_generate_appointments_from_schedule();
void reception_book_adhoc_appointment();
void reception_view_daily_clinic_schedule();
void reception_update_appointment_status_or_time();

void reception_view_patient_transaction_history();
void reception_issue_invoice();
void reception_record_payment();
void reception_void_unpaid_invoice();
void reception_issue_refund();

// ============================================================================
// THERAPIST END-NODE ACTIONS (9 Standalone void() Functions)
// ============================================================================
void therapist_view_todays_appointments();
void therapist_view_appointments_by_date_range();
void therapist_view_recurring_schedule_slots();

void therapist_view_patient_demographics_and_history();
void therapist_view_patient_initial_assessments();
void therapist_view_patient_treatment_logs();

void therapist_record_initial_assessment();
void therapist_complete_appointment_and_log_treatment();
void therapist_view_recent_treatment_logs();

} // namespace pmis
