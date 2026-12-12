/*
 * Hostel Leave Management System (revised)
 *
 * Menu-driven C program:
 *  - Students apply with dates, leave type and reason
 *  - Warden approves or rejects
 *  - Balance is deducted only AFTER approval
 *  - Requests exceeding the balance are refused automatically
 *  - Data is saved in a binary file (hostel_data.bin)
 *  - Every action is logged with a timestamp (hostel_log.txt)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <limits.h>
#include <time.h>
#include <stdarg.h>
#include <stdint.h>
 
#define DATA_FILE        "hostel_data.bin"
#define LOG_FILE         "hostel_log.txt"
#define DATA_MAGIC       "HLS1"
#define REASON_LEN       80
#define WARDEN_PASSWORD  "warden123"      /* change me */
#define DEFAULT_BALANCE  12
#define NAME_LEN         40
 
/* ---------- Types ---------- */
 
typedef struct { int d, m, y; } Date;
 
typedef struct {
    int  id;
    char name[NAME_LEN];
    int  balance;                 /* remaining leave days (deducted on approval) */
} Student;
 
typedef enum {
    LEAVE_PENDING, LEAVE_APPROVED, LEAVE_REJECTED, LEAVE_CANCELLED
} LeaveStatus;
 
typedef enum {
    TYPE_CASUAL, TYPE_MEDICAL, TYPE_EMERGENCY, TYPE_HOME, TYPE_OTHER, TYPE_COUNT
} LeaveType;
 
typedef struct {
    int         id;
    int         student_id;
    Date        from, to;
    int         days;
    LeaveType   type;
    char        reason[REASON_LEN];
    LeaveStatus status;
} Leave;
 
static Student *students = NULL;
static size_t   num_students = 0, cap_students = 0;
static Leave   *leaves = NULL;
static size_t   num_leaves = 0, cap_leaves = 0;
static int      next_leave_id = 1;
 
static bool date_override_set = false;
static Date today_override;
 
static const char *status_str(LeaveStatus s) {
    static const char *names[] = {"PENDING", "APPROVED", "REJECTED", "CANCELLED"};
    return names[s];
}
 
static const char *type_str(LeaveType t) {
    static const char *names[] = {"Casual", "Medical", "Emergency", "Home visit", "Other"};
    return (t >= 0 && t < TYPE_COUNT) ? names[t] : "?";
}
 
/* ---------- Logging ---------- */
 
static void log_action(const char *fmt, ...) {
    FILE *f = fopen(LOG_FILE, "a");
    if (!f) return;
    time_t t = time(NULL);
    char ts[32];
    strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", localtime(&t));
    fprintf(f, "[%s] ", ts);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}
 
/* ---------- Dates ---------- */
 
static bool is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }
 
static int days_in_month(int m, int y) {
    static const int dim[] = {0,31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) return 0;
    return (m == 2 && is_leap(y)) ? 29 : dim[m];
}
 
static bool is_valid_date(Date d) {
    return d.y >= 1900 && d.y <= 9999 && d.m >= 1 && d.m <= 12 &&
           d.d >= 1 && d.d <= days_in_month(d.m, d.y);
}
 
static long date_to_serial(Date dt) {
    int y = dt.y, m = dt.m;
    if (m <= 2) { y--; m += 12; }
    return 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + dt.d;
}
 
static int inclusive_days(Date a, Date b) {
    return (int)(date_to_serial(b) - date_to_serial(a)) + 1;
}
 
static int date_cmp(Date a, Date b) {
    if (a.y != b.y) return a.y - b.y;
    if (a.m != b.m) return a.m - b.m;
    return a.d - b.d;
}
 
static bool date_in_range(Date day, Date from, Date to) {
    return date_cmp(day, from) >= 0 && date_cmp(day, to) <= 0;
}
 
static Date get_today(void) {
    if (date_override_set) return today_override;
    time_t t = time(NULL);
    struct tm *lt = localtime(&t);
    Date d = { lt->tm_mday, lt->tm_mon + 1, lt->tm_year + 1900 };
    return d;
}
 
/* ---------- Input helpers ---------- */
 
static bool read_line(const char *prompt, char *buf, size_t n) {
    if (prompt) { printf("%s", prompt); fflush(stdout); }
    if (!fgets(buf, (int)n, stdin)) return false;
    size_t len = strlen(buf);
    if (len && buf[len - 1] == '\n') buf[len - 1] = '\0';
    else { int c; while ((c = getchar()) != '\n' && c != EOF); }   /* discard overflow */
    return true;
}
 
static bool read_int(const char *prompt, int *out) {
    char buf[64];
    for (;;) {
        if (!read_line(prompt, buf, sizeof buf)) return false;
        char *end;
        long v = strtol(buf, &end, 10);
        if (end != buf && *end == '\0' && v >= INT_MIN && v <= INT_MAX) {
            *out = (int)v;
            return true;
        }
        printf("Invalid number, try again.\n");
    }
}
 
static bool read_date(const char *prompt, Date *dt) {
    char buf[64];
    for (;;) {
        printf("%s (DD MM YYYY): ", prompt);
        if (!read_line(NULL, buf, sizeof buf)) return false;
        Date d;
        if (sscanf(buf, "%d%*[ /-]%d%*[ /-]%d", &d.d, &d.m, &d.y) == 3 && is_valid_date(d)) {
            *dt = d;
            return true;
        }
        printf("Invalid date, try again.\n");
    }
}
 
/* ---------- Storage ---------- */
 
static Student *find_student(int id) {
    for (size_t i = 0; i < num_students; i++)
        if (students[i].id == id) return &students[i];
    return NULL;
}
 
static Leave *find_leave(int id) {
    for (size_t i = 0; i < num_leaves; i++)
        if (leaves[i].id == id) return &leaves[i];
    return NULL;
}
 
static bool add_student_record(int id, const char *name, int balance) {
    if (find_student(id)) return false;
    if (num_students == cap_students) {
        size_t nc = cap_students ? cap_students * 2 : 16;
        Student *p = realloc(students, nc * sizeof *p);
        if (!p) return false;
        students = p; cap_students = nc;
    }
    Student *s = &students[num_students++];
    s->id = id;
    snprintf(s->name, sizeof s->name, "%s", name);
    s->balance = balance;
    return true;
}
 
static Leave *add_leave_record(void) {
    if (num_leaves == cap_leaves) {
        size_t nc = cap_leaves ? cap_leaves * 2 : 32;
        Leave *p = realloc(leaves, nc * sizeof *p);
        if (!p) return NULL;
        leaves = p; cap_leaves = nc;
    }
    return &leaves[num_leaves++];
}
 
static void seed_sample_students(void) {
    static const struct { int id; const char *name; int bal; } demo[] = {
        {101, "Aarav Sharma",    12}, {102, "Priya Patel",     10},
        {103, "Rohan Mehta",     15}, {104, "Sneha Gupta",      8},
        {105, "Vikram Singh",    12}, {106, "Ananya Reddy",    12},
        {107, "Karthik Iyer",    10}, {108, "Meera Nair",      14},
        {109, "Arjun Verma",     12}, {110, "Diya Kapoor",      9},
        {111, "Rahul Joshi",     12}, {112, "Ishita Banerjee", 11},
        {113, "Aditya Rao",      15}, {114, "Kavya Menon",     12},
        {115, "Siddharth Das",    7}, {116, "Neha Choudhary",  12},
        {117, "Manish Yadav",    13}, {118, "Pooja Desai",     12},
        {119, "Harsh Agarwal",   10}, {120, "Tanvi Kulkarni",  12},
    };
    for (size_t i = 0; i < sizeof demo / sizeof demo[0]; i++)
        add_student_record(demo[i].id, demo[i].name, demo[i].bal);
}
 
typedef struct {
    char     magic[4];
    uint32_t num_students;
    uint32_t num_leaves;
    int32_t  next_leave_id;
} FileHeader;
 
static bool save_data(void) {
    FILE *f = fopen(DATA_FILE, "wb");
    if (!f) { printf("Warning: could not save to %s\n", DATA_FILE); return false; }
    FileHeader h;
    memcpy(h.magic, DATA_MAGIC, 4);
    h.num_students  = (uint32_t)num_students;
    h.num_leaves    = (uint32_t)num_leaves;
    h.next_leave_id = next_leave_id;
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 &&
              (num_students == 0 || fwrite(students, sizeof *students, num_students, f) == num_students) &&
              (num_leaves   == 0 || fwrite(leaves,   sizeof *leaves,   num_leaves,   f) == num_leaves);
    if (fclose(f) != 0) ok = false;
    if (!ok) printf("Warning: error while saving data.\n");
    return ok;
}
 
static bool load_data(void) {
    FILE *f = fopen(DATA_FILE, "rb");
    if (!f) return false;
    FileHeader h;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, DATA_MAGIC, 4) != 0 ||
        h.num_students > 1000000 || h.num_leaves > 10000000) {
        printf("Data file is invalid or from another version; starting fresh.\n");
        fclose(f);
        return false;
    }
    bool ok = true;
    if (h.num_students) {
        students = malloc(h.num_students * sizeof *students);
        ok = students && fread(students, sizeof *students, h.num_students, f) == h.num_students;
        if (ok) { num_students = cap_students = h.num_students; }
    }
    if (ok && h.num_leaves) {
        leaves = malloc(h.num_leaves * sizeof *leaves);
        ok = leaves && fread(leaves, sizeof *leaves, h.num_leaves, f) == h.num_leaves;
        if (ok) { num_leaves = cap_leaves = h.num_leaves; }
    }
    fclose(f);
    if (!ok) {
        printf("Data file is corrupt; starting fresh.\n");
        free(students); free(leaves);
        students = NULL; leaves = NULL;
        num_students = cap_students = num_leaves = cap_leaves = 0;
        return false;
    }
    next_leave_id = h.next_leave_id;
    return true;
}
 
/* ---------- Leave logic ---------- */
 
static bool is_active(const Leave *l) {
    return l->status == LEAVE_PENDING || l->status == LEAVE_APPROVED;
}
 
static const Leave *find_overlap(int student_id, Date from, Date to) {
    for (size_t i = 0; i < num_leaves; i++) {
        const Leave *l = &leaves[i];
        if (l->student_id == student_id && is_active(l) &&
            date_cmp(from, l->to) <= 0 && date_cmp(to, l->from) >= 0)
            return l;
    }
    return NULL;
}
 
/* Pure validation: returns true if OK, otherwise writes reason into err. */
static bool validate_leave(const Student *s, Date from, Date to, Date today,
                           char *err, size_t n) {
    if (date_cmp(from, to) > 0) {
        snprintf(err, n, "From date is after To date.");
        return false;
    }
    if (date_cmp(from, today) < 0) {
        snprintf(err, n, "Leave cannot start in the past (today is %02d/%02d/%04d).",
                 today.d, today.m, today.y);
        return false;
    }
    int days = inclusive_days(from, to);
    if (days > s->balance) {
        snprintf(err, n, "Requested %d day(s) but only %d available.", days, s->balance);
        return false;
    }
    const Leave *o = find_overlap(s->id, from, to);
    if (o) {
        snprintf(err, n, "Overlaps with leave #%d (%02d/%02d/%04d - %02d/%02d/%04d, %s).",
                 o->id, o->from.d, o->from.m, o->from.y,
                 o->to.d, o->to.m, o->to.y, status_str(o->status));
        return false;
    }
    return true;
}
 
static void print_leave(const Leave *l) {
    printf("#%-4d %02d/%02d/%04d - %02d/%02d/%04d  %3d day(s)  %-10s %-9s  \"%s\"\n", l->id,
           l->from.d, l->from.m, l->from.y, l->to.d, l->to.m, l->to.y,
           l->days, type_str(l->type), status_str(l->status), l->reason);
}
 
static bool read_leave_type(LeaveType *out) {
    printf("Leave type:\n");
    for (int i = 0; i < TYPE_COUNT; i++) printf("  %d. %s\n", i + 1, type_str((LeaveType)i));
    for (;;) {
        int c;
        if (!read_int("Type (1-5): ", &c)) return false;
        if (c >= 1 && c <= TYPE_COUNT) { *out = (LeaveType)(c - 1); return true; }
        printf("Choose a number from 1 to %d.\n", TYPE_COUNT);
    }
}
 
static void apply_leave(void) {
    printf("\n--- Apply for Leave ---\n");
    int id;
    if (!read_int("Student ID: ", &id)) return;
    Student *s = find_student(id);
    if (!s) { printf("Student not found.\n"); return; }
 
    printf("Student: %s | Remaining balance: %d day(s)\n", s->name, s->balance);
    Date from, to;
    LeaveType type;
    char reason[REASON_LEN];
    if (!read_date("From date", &from) || !read_date("To date  ", &to)) return;
    if (!read_leave_type(&type)) return;
    for (;;) {
        if (!read_line("Reason: ", reason, sizeof reason)) return;
        if (reason[0]) break;
        printf("Reason cannot be empty.\n");
    }
 
    char err[160];
    if (!validate_leave(s, from, to, get_today(), err, sizeof err)) {
        printf("*** REFUSED: %s\n", err);
        log_action("APPLY REFUSED student=%d (%s) %02d/%02d/%04d-%02d/%02d/%04d type=%s: %s",
                   id, s->name, from.d, from.m, from.y, to.d, to.m, to.y, type_str(type), err);
        return;
    }
 
    Leave *l = add_leave_record();
    if (!l) { printf("Out of memory.\n"); return; }
    memset(l, 0, sizeof *l);
    l->id = next_leave_id++;
    l->student_id = id;
    l->from = from; l->to = to;
    l->days = inclusive_days(from, to);
    l->type = type;
    snprintf(l->reason, sizeof l->reason, "%s", reason);
    l->status = LEAVE_PENDING;
 
    printf("Leave #%d submitted (%d day(s), %s) and is PENDING warden approval.\n"
           "Balance is deducted only when the warden approves.\n",
           l->id, l->days, type_str(type));
    log_action("APPLY leave=%d student=%d (%s) %02d/%02d/%04d-%02d/%02d/%04d days=%d type=%s reason=\"%s\"",
               l->id, id, s->name, from.d, from.m, from.y, to.d, to.m, to.y,
               l->days, type_str(type), l->reason);
    save_data();
}
 
static void cancel_leave(void) {
    printf("\n--- Cancel Leave ---\n");
    int id;
    if (!read_int("Student ID: ", &id)) return;
    Student *s = find_student(id);
    if (!s) { printf("Student not found.\n"); return; }
 
    Date today = get_today();
    bool any = false;
    for (size_t i = 0; i < num_leaves; i++) {
        Leave *l = &leaves[i];
        if (l->student_id != id || !is_active(l)) continue;
        if (l->status == LEAVE_APPROVED && date_cmp(l->from, today) <= 0) continue;
        print_leave(l);
        any = true;
    }
    if (!any) { printf("Nothing cancellable (pending or not-yet-started leaves only).\n"); return; }
 
    int lid;
    if (!read_int("Leave # to cancel (-1 to go back): ", &lid) || lid < 0) {
        printf("Cancelled.\n"); return;
    }
    Leave *l = find_leave(lid);
    if (!l || l->student_id != id || !is_active(l) ||
        (l->status == LEAVE_APPROVED && date_cmp(l->from, today) <= 0)) {
        printf("Invalid selection.\n"); return;
    }
    bool refund = (l->status == LEAVE_APPROVED);     /* only approved leaves were deducted */
    l->status = LEAVE_CANCELLED;
    if (refund) s->balance += l->days;
    printf("Leave #%d cancelled.%s Balance: %d day(s).\n", l->id,
           refund ? " Days refunded." : "", s->balance);
    log_action("CANCEL leave=%d student=%d refunded=%d new_balance=%d",
               l->id, id, refund ? l->days : 0, s->balance);
    save_data();
}
 
static void show_history(void) {
    printf("\n--- Leave History ---\n");
    int id;
    if (!read_int("Student ID: ", &id)) return;
    Student *s = find_student(id);
    if (!s) { printf("Student not found.\n"); return; }
    printf("%s (balance %d)\n", s->name, s->balance);
    bool any = false;
    for (size_t i = 0; i < num_leaves; i++)
        if (leaves[i].student_id == id) { print_leave(&leaves[i]); any = true; }
    if (!any) printf("No leave records.\n");
}
 
static void show_balances(void) {
    printf("\n--- Leave Balances ---\n");
    printf("%-6s %-22s %s\n", "ID", "Name", "Balance");
    printf("-------------------------------------\n");
    for (size_t i = 0; i < num_students; i++)
        printf("%-6d %-22s %d\n", students[i].id, students[i].name, students[i].balance);
}
 
static void list_on_leave_today(void) {
    Date today = get_today();
    printf("\n--- Students on Leave Today (%02d/%02d/%04d) ---\n", today.d, today.m, today.y);
    bool found = false;
    for (size_t i = 0; i < num_leaves; i++) {
        const Leave *l = &leaves[i];
        if (l->status != LEAVE_APPROVED || !date_in_range(today, l->from, l->to)) continue;
        const Student *s = find_student(l->student_id);
        printf("* %s (ID %d)  %02d/%02d/%04d - %02d/%02d/%04d\n",
               s ? s->name : "?", l->student_id,
               l->from.d, l->from.m, l->from.y, l->to.d, l->to.m, l->to.y);
        found = true;
    }
    if (!found) printf("No students are on leave today.\n");
}
 
/* ---------- Warden functions ---------- */
 
static void warden_review(void) {
    printf("\n--- Pending Leave Applications ---\n");
    bool found = false;
    for (size_t i = 0; i < num_leaves; i++) {
        const Leave *l = &leaves[i];
        if (l->status != LEAVE_PENDING) continue;
        const Student *s = find_student(l->student_id);
        printf("#%-4d %s (ID %d, balance %d)  %02d/%02d/%04d - %02d/%02d/%04d  (%d days)  %s: \"%s\"\n",
               l->id, s ? s->name : "?", l->student_id, s ? s->balance : 0,
               l->from.d, l->from.m, l->from.y, l->to.d, l->to.m, l->to.y, l->days,
               type_str(l->type), l->reason);
        found = true;
    }
    if (!found) { printf("No pending applications.\n"); return; }
 
    int lid, choice;
    if (!read_int("Leave # to process (-1 to cancel): ", &lid)) return;
    if (lid == -1) { printf("Cancelled.\n"); return; }
    Leave *l = find_leave(lid);
    if (!l || l->status != LEAVE_PENDING) { printf("Invalid selection.\n"); return; }
 
    if (!read_int("1 = Approve   2 = Reject : ", &choice)) return;
    Student *s = find_student(l->student_id);
    if (!s) { printf("Student record missing.\n"); return; }
    if (choice == 1) {
        if (l->days > s->balance) {          /* re-check at approval time */
            l->status = LEAVE_REJECTED;
            printf("Cannot approve: needs %d day(s) but balance is %d. Request REJECTED automatically.\n",
                   l->days, s->balance);
            log_action("AUTO-REJECT leave=%d student=%d days=%d balance=%d",
                       l->id, s->id, l->days, s->balance);
        } else {
            s->balance -= l->days;           /* deduct only now */
            l->status = LEAVE_APPROVED;
            printf("Leave #%d APPROVED. New balance for %s: %d day(s)\n", l->id, s->name, s->balance);
            log_action("APPROVE leave=%d student=%d days=%d new_balance=%d",
                       l->id, s->id, l->days, s->balance);
        }
    } else if (choice == 2) {
        l->status = LEAVE_REJECTED;
        printf("Leave #%d REJECTED. Balance unchanged (%d).\n", l->id, s->balance);
        log_action("REJECT leave=%d student=%d", l->id, s->id);
    } else {
        printf("Cancelled.\n");
        return;
    }
    save_data();
}
 
static void warden_add_student(void) {
    int id, bal;
    char name[NAME_LEN];
    if (!read_int("New student ID: ", &id)) return;
    if (id <= 0) { printf("ID must be positive.\n"); return; }
    if (find_student(id)) { printf("ID already exists.\n"); return; }
    if (!read_line("Name: ", name, sizeof name) || name[0] == '\0') {
        printf("Name cannot be empty.\n"); return;
    }
    char prompt[64];
    snprintf(prompt, sizeof prompt, "Initial balance [%d]: ", DEFAULT_BALANCE);
    char buf[32];
    if (!read_line(prompt, buf, sizeof buf)) return;
    bal = buf[0] ? atoi(buf) : DEFAULT_BALANCE;
    if (bal < 0) bal = 0;
    if (add_student_record(id, name, bal)) {
        printf("Added %s.\n", name);
        log_action("ADD STUDENT id=%d name=\"%s\" balance=%d", id, name, bal);
        save_data();
    }
    else printf("Could not add student.\n");
}
 
static void warden_remove_student(void) {
    int id;
    if (!read_int("Student ID to remove: ", &id)) return;
    size_t idx = 0;
    while (idx < num_students && students[idx].id != id) idx++;
    if (idx == num_students) { printf("Student not found.\n"); return; }
    for (size_t i = 0; i < num_leaves; i++)
        if (leaves[i].student_id == id && is_active(&leaves[i])) {
            printf("Cannot remove: student has pending/approved leaves.\n");
            return;
        }
    printf("Removed %s.\n", students[idx].name);
    log_action("REMOVE STUDENT id=%d name=\"%s\"", id, students[idx].name);
    memmove(&students[idx], &students[idx + 1], (num_students - idx - 1) * sizeof *students);
    num_students--;
    save_data();
}
 
static void warden_reset_balances(void) {
    int days;
    if (!read_int("New allowance per student (days): ", &days) || days < 0) {
        printf("Cancelled.\n"); return;
    }
    for (size_t i = 0; i < num_students; i++) students[i].balance = days;
    printf("All balances reset to %d day(s).\n", days);
    log_action("RESET BALANCES to %d for %zu student(s)", days, num_students);
    save_data();
}
 
static void warden_set_date(void) {
    char buf[8];
    if (!read_line("Use simulated date? (y = set, n = back to system date): ", buf, sizeof buf)) return;
    if (buf[0] == 'y' || buf[0] == 'Y') {
        Date d;
        if (read_date("Simulated today", &d)) {
            today_override = d; date_override_set = true;
            log_action("SIMULATED DATE set to %02d/%02d/%04d", d.d, d.m, d.y);
        }
    } else {
        date_override_set = false;
        printf("Using system date.\n");
        log_action("SIMULATED DATE cleared");
    }
}
 
static void warden_view_log(void) {
    enum { SHOW = 25, W = 300 };
    FILE *f = fopen(LOG_FILE, "r");
    if (!f) { printf("No log yet.\n"); return; }
    static char ring[SHOW][W];
    int total = 0;
    while (fgets(ring[total % SHOW], W, f)) total++;
    fclose(f);
    printf("\n--- Activity Log (last %d entries) ---\n", total < SHOW ? total : SHOW);
    for (int i = total > SHOW ? total - SHOW : 0; i < total; i++)
        fputs(ring[i % SHOW], stdout);
    if (total == 0) printf("(empty)\n");
}
 
static void warden_menu(void) {
    char pw[64];
    if (!read_line("Warden password: ", pw, sizeof pw)) return;
    if (strcmp(pw, WARDEN_PASSWORD) != 0) {
        printf("Wrong password.\n");
        log_action("WARDEN LOGIN FAILED");
        return;
    }
    log_action("WARDEN LOGIN");
 
    int ch;
    do {
        printf("\n---- Warden Menu ----\n");
        printf("1. Approve / Reject pending leaves\n");
        printf("2. Add student\n");
        printf("3. Remove student\n");
        printf("4. Reset all balances\n");
        printf("5. Set / clear simulated date\n");
        printf("6. View activity log\n");
        printf("0. Back\n");
        if (!read_int("Choice: ", &ch)) return;
        switch (ch) {
            case 1: warden_review();          break;
            case 2: warden_add_student();     break;
            case 3: warden_remove_student();  break;
            case 4: warden_reset_balances();  break;
            case 5: warden_set_date();        break;
            case 6: warden_view_log();        break;
            case 0:                           break;
            default: printf("Invalid choice.\n");
        }
    } while (ch != 0);
}
 
/* ---------- Main ---------- */
 
static void menu(void) {
    int ch;
    do {
        printf("\n========== Hostel Leave System ==========\n");
        printf("1. Apply for leave\n");
        printf("2. Cancel a leave\n");
        printf("3. My leave history\n");
        printf("4. Show leave balances\n");
        printf("5. List students on leave today\n");
        printf("6. Warden menu\n");
        printf("0. Exit\n");
        if (!read_int("Choice: ", &ch)) { printf("\n"); break; }   /* EOF */
        switch (ch) {
            case 1: apply_leave();          break;
            case 2: cancel_leave();         break;
            case 3: show_history();         break;
            case 4: show_balances();        break;
            case 5: list_on_leave_today();  break;
            case 6: warden_menu();          break;
            case 0: printf("Goodbye.\n");   break;
            default: printf("Invalid choice.\n");
        }
    } while (ch != 0);
}
 
int main(void) {
    if (!load_data()) {
        seed_sample_students();
        save_data();
    }
    log_action("SYSTEM START (%zu students, %zu leave records)", num_students, num_leaves);
    menu();
    save_data();
    log_action("SYSTEM EXIT");
    free(students);
    free(leaves);
    return 0;
}
 
