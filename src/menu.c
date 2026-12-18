#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "menu.h"
#include "common.h"
#include "types.h"
#include "utils.h"
#include "ui.h"
#include "auth.h"
#include "storage.h"
#include "student.h"
#include "course.h"
#include "class.h"
#include "score.h"
#include "stats.h"
#include "export.h"

/* 模块负责人：组员 C */

/* 每页行数，AC-56 要求超过 15 行分页 */
#define PAGE_SIZE 15

/* 日志查询显示的最近条数，FR-17 */
#define LOG_TAIL 20

/* ---------------- 分页 ---------------- */

/*
 * 分页显示的通用外壳。
 *
 * 调用方先把数据准备好，本函数负责「每 PAGE_SIZE 行停一次」，
 * 到页尾提示「回车继续，q 结束」。
 *
 * 返回 1 表示用户要继续看，0 表示用户输入 q 中止。
 * 调用方据此决定是否继续后面的打印。
 */
static int page_break(size_t shown, size_t total)
{
    char buf[16];

    if (shown == 0 || shown % PAGE_SIZE != 0 || shown >= total) {
        return 1;                      /* 未到页尾，或已是最后一批 */
    }
    printf("\n  已显示 %zu / %zu 条（回车继续，q 结束）", shown, total);
    if (ui_read_line(": ", buf, sizeof buf) != 0) {
        return 0;                      /* EOF 视为中止 */
    }
    if (buf[0] == 'q' || buf[0] == 'Q') {
        return 0;
    }
    return 1;
}

/* ---------------- 排序用的比较函数 ---------------- */

/* 学生按学号升序（AC-54） */
static int cmp_student_no(const void *a, const void *b)
{
    const Student *x = (const Student *)a;
    const Student *y = (const Student *)b;

    return strcmp(x->student_no, y->student_no);
}

/* 课程按课程号升序（AC-54） */
static int cmp_course_no(const void *a, const void *b)
{
    const Course *x = (const Course *)a;
    const Course *y = (const Course *)b;

    return strcmp(x->course_no, y->course_no);
}

/* 成绩按总评降序（AC-55）；同分按学号升序，保证顺序稳定 */
static int cmp_score_final_desc(const void *a, const void *b)
{
    const Score *x = (const Score *)a;
    const Score *y = (const Score *)b;

    if (x->final_score > y->final_score) {
        return -1;
    }
    if (x->final_score < y->final_score) {
        return 1;
    }
    return 0;
}

/* ---------------- 列表打印 ---------------- */

/*
 * 打印学生列表。
 *
 * list 是调用方准备好的临时列表，本函数只负责显示。
 * 分页由 page_break 统一处理。
 */
static void print_students(const Database *db, const StudentList *list)
{
    static const int widths[] = { 14, 12, 6, 12, 20 };
    static const char *head[] = { "学号", "姓名", "性别", "班级", "手机" };
    size_t i;

    if (list->count == 0) {
        printf("\n  没有匹配的学生。\n");
        return;
    }

    printf("\n");
    ui_row(head, widths, 5);
    ui_rule(widths, 5);

    for (i = 0; i < list->count; i++) {
        const Student *s = &list->items[i];
        const Class   *c = cls_find((Database *)db, s->class_id);
        const char    *cells[5];

        /* 班级不存在时显示 -，避免显示 0 */
        cells[0] = s->student_no;
        cells[1] = s->name;
        cells[2] = s->gender;
        cells[3] = (c != NULL) ? c->name : "-";
        cells[4] = (s->phone[0] != '\0') ? s->phone : "-";

        ui_row(cells, widths, 5);

        if (!page_break(i + 1, list->count)) {
            printf("  已中止。\n");
            return;
        }
    }
    printf("\n  共 %zu 名学生。\n", list->count);
}

/*
 * 打印班级列表。
 */
static void print_classes(const Database *db, const ClassList *list)
{
    static const int widths[] = { 14, 16, 10, 12, 8 };
    static const char *head[] = { "班级", "专业", "入学年份", "班主任", "人数" };
    size_t i;

    if (list->count == 0) {
        printf("\n  没有匹配的班级。\n");
        return;
    }

    printf("\n");
    ui_row(head, widths, 5);
    ui_rule(widths, 5);

    for (i = 0; i < list->count; i++) {
        const Class *c = &list->items[i];
        char         year[16];
        char         cnt[16];
        const char  *cells[5];

        snprintf(year, sizeof year, "%d", c->grade_year);
        snprintf(cnt, sizeof cnt, "%d", cls_student_count(db, c->id));

        cells[0] = c->name;
        cells[1] = c->major;
        cells[2] = year;
        cells[3] = (c->advisor[0] != '\0') ? c->advisor : "-";
        cells[4] = cnt;

        ui_row(cells, widths, 5);

        if (!page_break(i + 1, list->count)) {
            printf("  已中止。\n");
            return;
        }
    }
    printf("\n  共 %zu 个班级。\n", list->count);
}

/*
 * 打印课程列表。
 */
static void print_courses(const CourseList *list)
{
    static const int widths[] = { 12, 20, 8, 8, 14, 12, 8 };
    static const char *head[] = { "课程号", "课程名", "学分", "学时",
                                  "学期", "教师", "类别" };
    size_t i;

    if (list->count == 0) {
        printf("\n  没有匹配的课程。\n");
        return;
    }

    printf("\n");
    ui_row(head, widths, 7);
    ui_rule(widths, 7);

    for (i = 0; i < list->count; i++) {
        const Course *c = &list->items[i];
        char          credit[16];
        char          hours[16];
        const char   *cells[7];

        snprintf(credit, sizeof credit, "%.1f", c->credit);
        snprintf(hours, sizeof hours, "%d", c->hours);

        cells[0] = c->course_no;
        cells[1] = c->name;
        cells[2] = credit;
        cells[3] = hours;
        cells[4] = c->term;
        cells[5] = (c->teacher[0] != '\0') ? c->teacher : "-";
        cells[6] = (c->category == CATEGORY_REQUIRED) ? "必修" : "选修";

        ui_row(cells, widths, 7);

        if (!page_break(i + 1, list->count)) {
            printf("  已中止。\n");
            return;
        }
    }
    printf("\n  共 %zu 门课程。\n", list->count);
}

/*
 * 打印成绩列表：课程名 + 平时 + 期末 + 总评 + 等级。
 *
 * 用于「按学生查成绩」，所以第一列是课程。
 */
static void print_scores_by_student(const Database *db, const ScoreList *list)
{
    static const int widths[] = { 12, 20, 8, 8, 8, 8 };
    static const char *head[] = { "课程号", "课程名", "学分",
                                  "平时", "期末", "总评" };
    size_t i;

    if (list->count == 0) {
        printf("\n  暂无成绩。\n");
        return;
    }

    printf("\n");
    ui_row(head, widths, 6);
    ui_rule(widths, 6);

    for (i = 0; i < list->count; i++) {
        const Score  *s = &list->items[i];
        const Course *c = course_find((Database *)db, s->course_id);
        char          credit[16];
        char          usual[16];
        char          exam[16];
        char          fin[16];
        const char   *cells[6];

        snprintf(credit, sizeof credit, "%.1f", (c != NULL) ? c->credit : 0.0);
        if (s->status == SCORE_NORMAL) {
            snprintf(usual, sizeof usual, "%.1f", s->usual);
            snprintf(exam, sizeof exam, "%.1f", s->exam);
            snprintf(fin, sizeof fin, "%.1f", s->final_score);
        } else {
            /* FR-25：缺考/缓考/免修/违纪不显示 0 分 */
            safe_strcpy(usual, sizeof usual, "-");
            safe_strcpy(exam, sizeof exam, "-");
            safe_strcpy(fin, sizeof fin, score_status_text(s->status));
        }

        cells[0] = (c != NULL) ? c->course_no : "-";
        cells[1] = (c != NULL) ? c->name : "-";
        cells[2] = credit;
        cells[3] = usual;
        cells[4] = exam;
        cells[5] = fin;

        ui_row(cells, widths, 6);

        if (!page_break(i + 1, list->count)) {
            printf("  已中止。\n");
            return;
        }
    }
    printf("\n  共 %zu 条成绩。\n", list->count);
}

/*
 * 打印成绩列表：学号 + 姓名 + 平时 + 期末 + 总评 + 等级。
 *
 * 用于「按课程查成绩」，所以第一列是学生。
 * 调用前应已按总评降序排序（AC-55）。
 */
static void print_scores_by_course(const Database *db, const ScoreList *list)
{
    static const int widths[] = { 14, 12, 8, 8, 8, 8 };
    static const char *head[] = { "学号", "姓名", "平时",
                                  "期末", "总评", "等级" };
    size_t i;

    if (list->count == 0) {
        printf("\n  暂无成绩。\n");
        return;
    }

    printf("\n");
    ui_row(head, widths, 6);
    ui_rule(widths, 6);

    for (i = 0; i < list->count; i++) {
        const Score   *s = &list->items[i];
        const Student *stu = student_find((Database *)db, s->student_id);
        char           usual[16];
        char           exam[16];
        char           fin[16];
        const char    *cells[6];

        if (s->status == SCORE_NORMAL) {
            snprintf(usual, sizeof usual, "%.1f", s->usual);
            snprintf(exam, sizeof exam, "%.1f", s->exam);
            snprintf(fin, sizeof fin, "%.1f", s->final_score);
        } else {
            safe_strcpy(usual, sizeof usual, "-");
            safe_strcpy(exam, sizeof exam, "-");
            safe_strcpy(fin, sizeof fin, "-");
        }

        cells[0] = (stu != NULL) ? stu->student_no : "-";
        cells[1] = (stu != NULL) ? stu->name : "-";
        cells[2] = usual;
        cells[3] = exam;
        cells[4] = fin;
        cells[5] = (s->status == SCORE_NORMAL)
                   ? score_grade_text(s->final_score)
                   : score_status_text(s->status);

        ui_row(cells, widths, 6);

        if (!page_break(i + 1, list->count)) {
            printf("  已中止。\n");
            return;
        }
    }
    printf("\n  共 %zu 条成绩。\n", list->count);
}

/* ---------------- 输入辅助 ---------------- */

/*
 * 读入学号并找到学生。
 *
 * 返回 NULL 表示用户取消或学号不存在，调用方直接返回即可。
 * 这里把「读输入 + 查记录」合并，省得每个流程都写一遍。
 */
static Student *prompt_student(Database *db, const char *prompt)
{
    char     no[CODE_LEN];
    Student *s;

    if (ui_read_line(prompt, no, sizeof no) != 0) {
        return NULL;
    }
    if (no[0] == '\0') {
        return NULL;                   /* 回车视为取消 */
    }
    s = student_find_no(db, no);
    if (s == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
    }
    return s;
}

/* 读入课程号并找到课程，语义同 prompt_student */
static Course *prompt_course(Database *db, const char *prompt)
{
    char    no[CODE_LEN];
    Course *c;

    if (ui_read_line(prompt, no, sizeof no) != 0) {
        return NULL;
    }
    if (no[0] == '\0') {
        return NULL;
    }
    c = course_find_no(db, no);
    if (c == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
    }
    return c;
}

/* 打印操作结果，成功或失败都给出中文提示 */
static void report(const char *action, Status st)
{
    if (st == STATUS_OK) {
        printf("\n  %s成功。\n", action);
    } else {
        printf("\n  %s失败：%s\n", action, status_text(st));
    }
}

/* ---------------- 学生管理 ---------------- */

/* 列出学生：支持按关键词和班级筛选，结果按学号升序 */
static void stu_flow_list(Database *db)
{
    char        keyword[NAME_LEN];
    char        buf[16];
    int         class_id = 0;
    StudentList out;

    ui_clear();
    ui_title("学生列表");

    if (ui_read_line("  关键词（学号或姓名，空=全部）: ", keyword,
                     sizeof keyword) != 0) {
        return;
    }
    if (ui_read_line("  班级编号（空=不限）: ", buf, sizeof buf) == 0
            && buf[0] != '\0') {
        class_id = atoi(buf);
        if (cls_find(db, class_id) == NULL) {
            printf("\n  班级不存在。\n");
            ui_pause();
            return;
        }
    }

    student_list_init(&out);
    if (student_list(db, keyword, class_id, &out) == STATUS_OK) {
        /* AC-54：学生列表按学号升序 */
        if (out.count > 1) {
            qsort(out.items, out.count, sizeof out.items[0], cmp_student_no);
        }
        print_students(db, &out);
    } else {
        printf("\n  查询失败。\n");
    }
    student_list_free(&out);
    ui_pause();
}

/* 新增学生 */
static void stu_flow_add(Database *db)
{
    Student s;
    char    buf[16];
    Status  st;

    ui_clear();
    ui_title("新增学生");

    memset(&s, 0, sizeof s);

    if (ui_read_line("  学号: ", s.student_no, sizeof s.student_no) != 0) {
        return;
    }
    if (ui_read_line("  姓名: ", s.name, sizeof s.name) != 0) {
        return;
    }
    if (ui_read_line("  性别（男/女）: ", s.gender, sizeof s.gender) != 0) {
        return;
    }
    if (ui_read_line("  班级编号: ", buf, sizeof buf) != 0) {
        return;
    }
    s.class_id = atoi(buf);
    if (cls_find(db, s.class_id) == NULL) {
        printf("\n  班级不存在。\n");
        ui_pause();
        return;
    }
    if (ui_read_int("  入学年份: ", &s.enroll_year) != 0) {
        return;
    }
    /* 以下字段可留空 */
    if (ui_read_line("  手机（可空）: ", s.phone, sizeof s.phone) != 0) {
        return;
    }
    if (ui_read_line("  邮箱（可空）: ", s.email, sizeof s.email) != 0) {
        return;
    }
    s.active = 1;                       /* 新增默认在读 */

    st = student_add(db, &s);
    if (st == STATUS_OK) {
        /* FR-20：新学生当场配账号，否则要等下次启动才补，演示"新增后登录"必失败 */
        auth_ensure_account(db, &s);
        audit_log(db, "admin", "STUDENT_ADD", s.student_no);
    }
    report("新增", st);
    ui_pause();
}

/* 修改学生：先查出来，回车表示不改 */
static void stu_flow_update(Database *db)
{
    Student *s;
    char     buf[NAME_LEN];
    char     num[16];
    int      v;
    Status   st;

    ui_clear();
    ui_title("修改学生");

    s = prompt_student(db, "  要修改的学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }

    printf("  （直接回车表示不修改该项）\n");
    printf("  当前姓名: %s\n", s->name);
    if (ui_read_line("  新姓名: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(s->name, sizeof s->name, buf);
    }

    printf("  当前性别: %s\n", s->gender);
    if (ui_read_line("  新性别: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(s->gender, sizeof s->gender, buf);
    }

    printf("  当前班级编号: %d\n", s->class_id);
    if (ui_read_line("  新班级编号: ", num, sizeof num) == 0
            && num[0] != '\0') {
        v = atoi(num);
        if (cls_find(db, v) == NULL) {
            printf("\n  班级不存在。\n");
            ui_pause();
            return;
        }
        s->class_id = v;
    }

    printf("  当前手机: %s\n", s->phone[0] != '\0' ? s->phone : "-");
    if (ui_read_line("  新手机: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(s->phone, sizeof s->phone, buf);
    }

    printf("  当前邮箱: %s\n", s->email[0] != '\0' ? s->email : "-");
    if (ui_read_line("  新邮箱: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(s->email, sizeof s->email, buf);
    }

    st = student_update(db, s);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "STUDENT_UPDATE", s->student_no);
    }
    report("修改", st);
    ui_pause();
}

/* 删除学生：有成绩时会被服务层拒绝 */
static void stu_flow_remove(Database *db)
{
    Student *s;
    Status   st;
    char     no[CODE_LEN];

    ui_clear();
    ui_title("删除学生");

    s = prompt_student(db, "  要删除的学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }
    /* 先把学号抄出来：student_remove 会 memmove 压缩数组，s 指向的内容随即变掉 */
    safe_strcpy(no, sizeof no, s->student_no);

    printf("  确认删除 %s（%s）？", s->name, s->student_no);
    if (!ui_confirm(" (y/n): ")) {
        printf("\n  已取消。\n");
        ui_pause();
        return;
    }

    st = student_remove(db, s->id);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "STUDENT_REMOVE", no);
    } else if (st == STATUS_ERR_STATE) {
        printf("\n  删除失败：该生已有成绩记录，请先删除成绩。\n");
        ui_pause();
        return;
    }
    report("删除", st);
    ui_pause();
}

/* 学生管理子菜单 */
static void menu_student_manage(Database *db)
{
    static const char *items[] = { "学生列表", "新增学生",
                                  "修改学生", "删除学生" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("学生管理", items, 4);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: stu_flow_list(db);   break;
        case 2: stu_flow_add(db);    break;
        case 3: stu_flow_update(db); break;
        case 4: stu_flow_remove(db); break;
        default: break;
        }
    }
}

/* ---------------- 班级管理 ---------------- */

/* 列出班级 */
static void cls_flow_list(Database *db)
{
    char      keyword[NAME_LEN];
    ClassList out;

    ui_clear();
    ui_title("班级列表");

    if (ui_read_line("  关键词（班级名或专业，空=全部）: ", keyword,
                     sizeof keyword) != 0) {
        return;
    }

    class_list_init(&out);
    if (cls_list(db, keyword, &out) == STATUS_OK) {
        print_classes(db, &out);
    } else {
        printf("\n  查询失败。\n");
    }
    class_list_free(&out);
    ui_pause();
}

/* 新增班级 */
static void cls_flow_add(Database *db)
{
    Class  c;
    Status st;

    ui_clear();
    ui_title("新增班级");

    memset(&c, 0, sizeof c);

    if (ui_read_line("  班级名（如 物联261）: ", c.name, sizeof c.name) != 0) {
        return;
    }
    if (ui_read_line("  专业: ", c.major, sizeof c.major) != 0) {
        return;
    }
    if (ui_read_int("  入学年份: ", &c.grade_year) != 0) {
        return;
    }
    if (ui_read_line("  班主任（可空）: ", c.advisor, sizeof c.advisor) != 0) {
        return;
    }

    st = cls_add(db, &c);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "CLASS_ADD", c.name);
    }
    report("新增", st);
    ui_pause();
}

/* 修改班级 */
static void cls_flow_update(Database *db)
{
    char    buf[NAME_LEN];
    char    num[16];
    int     id;
    Class  *c;
    Status  st;

    ui_clear();
    ui_title("修改班级");

    if (ui_read_int("  要修改的班级编号: ", &id) != 0) {
        return;
    }
    c = cls_find(db, id);
    if (c == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
        ui_pause();
        return;
    }

    printf("  （直接回车表示不修改该项）\n");
    printf("  当前班级名: %s\n", c->name);
    if (ui_read_line("  新班级名: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->name, sizeof c->name, buf);
    }

    printf("  当前专业: %s\n", c->major);
    if (ui_read_line("  新专业: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->major, sizeof c->major, buf);
    }

    printf("  当前班主任: %s\n", c->advisor[0] != '\0' ? c->advisor : "-");
    if (ui_read_line("  新班主任: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->advisor, sizeof c->advisor, buf);
    }

    printf("  当前入学年份: %d\n", c->grade_year);
    if (ui_read_line("  新入学年份: ", num, sizeof num) == 0
            && num[0] != '\0') {
        c->grade_year = atoi(num);
    }

    st = cls_update(db, c);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "CLASS_UPDATE", c->name);
    }
    report("修改", st);
    ui_pause();
}

/* 删除班级：班内还有学生时会被拒绝（BR-06） */
static void cls_flow_remove(Database *db)
{
    int     id;
    Class  *c;
    Status  st;

    ui_clear();
    ui_title("删除班级");

    if (ui_read_int("  要删除的班级编号: ", &id) != 0) {
        return;
    }
    c = cls_find(db, id);
    if (c == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
        ui_pause();
        return;
    }

    printf("  确认删除 %s？", c->name);
    if (!ui_confirm(" (y/n): ")) {
        printf("\n  已取消。\n");
        ui_pause();
        return;
    }

    st = cls_remove(db, id);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "CLASS_REMOVE", c->name);
    } else if (st == STATUS_ERR_STATE) {
        printf("\n  删除失败：该班仍有 %d 名学生，请先转出或删除学生。\n",
               cls_student_count(db, id));
        ui_pause();
        return;
    }
    report("删除", st);
    ui_pause();
}

/* 班级管理子菜单 */
static void menu_class_manage(Database *db)
{
    static const char *items[] = { "班级列表", "新增班级",
                                  "修改班级", "删除班级" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("班级管理", items, 4);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: cls_flow_list(db);   break;
        case 2: cls_flow_add(db);    break;
        case 3: cls_flow_update(db); break;
        case 4: cls_flow_remove(db); break;
        default: break;
        }
    }
}

/* ---------------- 课程管理 ---------------- */

/* 列出课程：支持按关键词和学期筛选（AC-64） */
static void course_flow_list(Database *db)
{
    char       keyword[NAME_LEN];
    char       term[TERM_LEN];
    CourseList out;

    ui_clear();
    ui_title("课程列表");

    if (ui_read_line("  关键词（课程号或课程名，空=全部）: ", keyword,
                     sizeof keyword) != 0) {
        return;
    }
    if (ui_read_line("  学期（形如 2026-2027-1，空=全部）: ", term,
                     sizeof term) != 0) {
        return;
    }

    course_list_init(&out);
    if (course_list(db, keyword, term, &out) == STATUS_OK) {
        /* AC-54：课程列表按课程号升序 */
        if (out.count > 1) {
            qsort(out.items, out.count, sizeof out.items[0], cmp_course_no);
        }
        print_courses(&out);
    } else {
        printf("\n  查询失败。\n");
    }
    course_list_free(&out);
    ui_pause();
}

/* 新增课程 */
static void course_flow_add(Database *db)
{
    Course c;
    char   buf[16];
    int    v;
    Status st;

    ui_clear();
    ui_title("新增课程");

    memset(&c, 0, sizeof c);

    if (ui_read_line("  课程号: ", c.course_no, sizeof c.course_no) != 0) {
        return;
    }
    if (ui_read_line("  课程名: ", c.name, sizeof c.name) != 0) {
        return;
    }
    if (ui_read_double("  学分（0.5~20）: ", &c.credit) != 0) {
        return;
    }
    if (ui_read_int("  学时（0~300）: ", &c.hours) != 0) {
        return;
    }
    if (ui_read_line("  学期（形如 2026-2027-1）: ", c.term,
                     sizeof c.term) != 0) {
        return;
    }
    if (ui_read_line("  授课教师（可空）: ", c.teacher,
                     sizeof c.teacher) != 0) {
        return;
    }
    if (ui_read_line("  类别（1=必修 2=选修）: ", buf, sizeof buf) != 0) {
        return;
    }
    v = atoi(buf);
    if (v != CATEGORY_REQUIRED && v != CATEGORY_ELECTIVE) {
        printf("\n  类别只能是 1 或 2。\n");
        ui_pause();
        return;
    }
    c.category = v;

    st = course_add(db, &c);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "COURSE_ADD", c.course_no);
    }
    report("新增", st);
    ui_pause();
}

/* 修改课程 */
static void course_flow_update(Database *db)
{
    Course *c;
    char    buf[NAME_LEN];
    char    num[16];
    Status  st;

    ui_clear();
    ui_title("修改课程");

    c = prompt_course(db, "  要修改的课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    printf("  （直接回车表示不修改该项）\n");
    printf("  当前课程名: %s\n", c->name);
    if (ui_read_line("  新课程名: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->name, sizeof c->name, buf);
    }

    printf("  当前学分: %.1f\n", c->credit);
    if (ui_read_line("  新学分: ", num, sizeof num) == 0 && num[0] != '\0') {
        c->credit = atof(num);
    }

    printf("  当前学时: %d\n", c->hours);
    if (ui_read_line("  新学时: ", num, sizeof num) == 0 && num[0] != '\0') {
        c->hours = atoi(num);
    }

    printf("  当前学期: %s\n", c->term);
    if (ui_read_line("  新学期: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->term, sizeof c->term, buf);
    }

    printf("  当前教师: %s\n", c->teacher[0] != '\0' ? c->teacher : "-");
    if (ui_read_line("  新教师: ", buf, sizeof buf) == 0 && buf[0] != '\0') {
        safe_strcpy(c->teacher, sizeof c->teacher, buf);
    }

    st = course_update(db, c);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "COURSE_UPDATE", c->course_no);
    }
    report("修改", st);
    ui_pause();
}

/* 删除课程：有成绩时会被拒绝（BR-07） */
static void course_flow_remove(Database *db)
{
    Course *c;
    Status  st;

    ui_clear();
    ui_title("删除课程");

    c = prompt_course(db, "  要删除的课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    printf("  确认删除 %s（%s）？", c->name, c->course_no);
    if (!ui_confirm(" (y/n): ")) {
        printf("\n  已取消。\n");
        ui_pause();
        return;
    }

    st = course_remove(db, c->id);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "COURSE_REMOVE", c->course_no);
    } else if (st == STATUS_ERR_STATE) {
        printf("\n  删除失败：该课程已有成绩记录，请先删除成绩。\n");
        ui_pause();
        return;
    }
    report("删除", st);
    ui_pause();
}

/* 课程管理子菜单 */
static void menu_course_manage(Database *db)
{
    static const char *items[] = { "课程列表", "新增课程",
                                  "修改课程", "删除课程" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("课程管理", items, 4);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: course_flow_list(db);   break;
        case 2: course_flow_add(db);    break;
        case 3: course_flow_update(db); break;
        case 4: course_flow_remove(db); break;
        default: break;
        }
    }
}

/* ---------------- 成绩管理 ---------------- */

/*
 * 录入成绩：同一学生同一课程重复录入视为修改（BR-05）。
 * 总评由 score_set 内部按 BR-01 算出，不让用户输入。
 */
static void score_flow_input(Database *db)
{
    Student *s;
    Course  *c;
    double   usual = 0.0;
    double   exam = 0.0;
    int      status = SCORE_NORMAL;
    Status   st;

    ui_clear();
    ui_title("录入成绩");

    s = prompt_student(db, "  学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }
    c = prompt_course(db, "  课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    printf("  学生: %s　课程: %s\n", s->name, c->name);
    /* 状态先问：非正常状态不需要填分数（FR-25） */
    {
        char buf[16];

        printf("  状态：0 正常 / 1 缺考 / 2 缓考 / 3 免修 / 4 违纪（空=正常）\n");
        if (ui_read_line("  状态: ", buf, sizeof buf) != 0) {
            return;
        }
        if (buf[0] != '\0') {
            /* 只接受单个 0~4 的字符，避免 atoi("abc") 被当成"正常"混过去 */
            if (buf[1] != '\0' || buf[0] < '0' || buf[0] > '4') {
                printf("\n  状态只能是 0~4。\n");
                ui_pause();
                return;
            }
            status = buf[0] - '0';
        }
    }
    if (status == SCORE_NORMAL) {
        if (ui_read_double("  平时分（0~100）: ", &usual) != 0) {
            return;
        }
        if (ui_read_double("  期末分（0~100）: ", &exam) != 0) {
            return;
        }
    } else {
        printf("  （%s 不计分数，按状态录入）\n", score_status_text(status));
        usual = 0.0;
        exam = 0.0;
    }

    st = score_set_full(db, s->id, c->id, usual, exam, status, "admin", 1);
    if (st == STATUS_OK) {
        const Score *sc = score_find(db, s->id, c->id);
        audit_log(db, "admin", "SCORE_SET", s->student_no);
        if (sc != NULL && sc->status != SCORE_NORMAL) {
            printf("\n  录入成功：%s。\n", score_status_text(sc->status));
        } else if (sc != NULL) {
            printf("\n  录入成功，总评 %.1f（%s）。\n",
                   sc->final_score, score_grade_text(sc->final_score));
        } else {
            printf("\n  录入成功。\n");
        }
    } else {
        report("录入", st);
    }
    ui_pause();
}

/* 按学生查成绩 */
static void score_flow_by_student(Database *db)
{
    Student   *s;
    ScoreList  out;

    ui_clear();
    ui_title("按学生查成绩");

    s = prompt_student(db, "  学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }

    printf("\n  %s（%s）的成绩：\n", s->name, s->student_no);

    score_list_init(&out);
    if (score_list_student(db, s->id, &out) == STATUS_OK) {
        print_scores_by_student(db, &out);
        /* 附上加权平均分与 GPA */
        {
            double weighted = 0.0;
            double gpa = 0.0;
            if (stats_student_gpa(db, s->id, &weighted, &gpa, NULL) == STATUS_OK) {
                printf("  加权平均分 %.2f　GPA %.2f\n", weighted, gpa);
            }
        }
    } else {
        printf("\n  暂无成绩。\n");
    }
    score_list_free(&out);
    ui_pause();
}

/* 按课程查成绩：按总评降序（AC-55） */
static void score_flow_by_course(Database *db)
{
    Course    *c;
    ScoreList  out;

    ui_clear();
    ui_title("按课程查成绩");

    c = prompt_course(db, "  课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    printf("\n  %s（%s）的成绩：\n", c->name, c->course_no);

    score_list_init(&out);
    if (score_list_course(db, c->id, &out) == STATUS_OK) {
        if (out.count > 1) {
            qsort(out.items, out.count, sizeof out.items[0],
                  cmp_score_final_desc);
        }
        print_scores_by_course(db, &out);
    } else {
        printf("\n  暂无成绩。\n");
    }
    score_list_free(&out);
    ui_pause();
}

/* 删除一条成绩 */
static void score_flow_remove(Database *db)
{
    Student *s;
    Course  *c;
    Status   st;

    ui_clear();
    ui_title("删除成绩");

    s = prompt_student(db, "  学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }
    c = prompt_course(db, "  课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    if (score_find(db, s->id, c->id) == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
        ui_pause();
        return;
    }

    printf("  确认删除 %s 的 %s 成绩？", s->name, c->name);
    if (!ui_confirm(" (y/n): ")) {
        printf("\n  已取消。\n");
        ui_pause();
        return;
    }

    st = score_remove(db, s->id, c->id);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "SCORE_REMOVE", s->student_no);
    }
    report("删除", st);
    ui_pause();
}

/* 成绩管理子菜单 */
static void menu_score_manage(Database *db)
{
    static const char *items[] = { "录入成绩", "按学生查成绩",
                                  "按课程查成绩", "删除成绩" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("成绩管理", items, 4);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: score_flow_input(db);      break;
        case 2: score_flow_by_student(db); break;
        case 3: score_flow_by_course(db);  break;
        case 4: score_flow_remove(db);     break;
        default: break;
        }
    }
}

/* ---------------- 统计报表 ---------------- */

/* 课程统计：人数、平均、最高、最低、及格率、五段分布 */
static void stats_flow_course(Database *db)
{
    Course      *c;
    CourseStats  st;
    char         term[TERM_LEN];
    int          i;

    ui_clear();
    ui_title("课程统计");

    c = prompt_course(db, "  课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }
    term[0] = '\0';
    if (ui_read_line("  学期（形如 2026-2027-1，空=不限）: ",
                     term, sizeof term) != 0) {
        return;
    }

    if (stats_course(db, c->id, &st, term) != STATUS_OK) {
        if (term[0] != '\0') {
            printf("\n  该课程不在 %s，或该学期暂无成绩。\n", term);
        } else {
            printf("\n  该课程暂无成绩，无法统计。\n");
        }
        ui_pause();
        return;
    }

    printf("\n  %s（%s）统计\n", c->name, c->course_no);
    printf("  ----------------------------------------\n");
    printf("  选课人数: %d\n", st.count);
    printf("  平均分:   %.2f\n", st.average);
    printf("  最高分:   %.1f\n", st.highest);
    printf("  最低分:   %.1f\n", st.lowest);
    printf("  及格率:   %.1f%%\n", st.pass_rate * 100.0);

    printf("\n  分数段分布\n");
    {
        static const char *labels[5] = { "< 60   不及格", "60-69  及格",
                                         "70-79  中等", "80-89  良好",
                                         "90-100 优秀" };
        for (i = 0; i < 5; i++) {
            double ratio = (st.count > 0)
                    ? (double)st.distribution[i] / (double)st.count : 0.0;
            printf("  %s  ", labels[i]);
            ui_bar(ratio, 30);
            printf(" %d 人 (%.0f%%)\n", st.distribution[i], ratio * 100.0);
        }
    }
    ui_pause();
}

/* 班级整体统计 */
static void stats_flow_class(Database *db)
{
    int         id;
    const Class *c;
    ClassStats  st;
    char        term[TERM_LEN];
    int         i;

    ui_clear();
    ui_title("班级统计");

    if (ui_read_int("  班级编号（0=全部）: ", &id) != 0) {
        return;
    }
    term[0] = '\0';
    if (ui_read_line("  学期（形如 2026-2027-1，空=不限）: ",
                     term, sizeof term) != 0) {
        return;
    }
    if (id > 0) {
        c = cls_find(db, id);
        if (c == NULL) {
            printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
            ui_pause();
            return;
        }
        printf("\n  %s 统计\n", c->name);
    } else {
        printf("\n  全部学生统计\n");
    }

    if (stats_class(db, id, &st, term) != STATUS_OK) {
        printf("\n  暂无成绩，无法统计。\n");
        ui_pause();
        return;
    }

    printf("  ----------------------------------------\n");
    printf("  有成绩人数: %d\n", st.count);
    printf("  加权平均分的平均: %.2f\n", st.average);
    printf("  最高: %.2f\n", st.highest);
    printf("  最低: %.2f\n", st.lowest);
    printf("  及格率: %.1f%%\n", st.pass_rate * 100.0);

    printf("\n  分数段分布\n");
    {
        static const char *labels[5] = { "< 60   不及格", "60-69  及格",
                                         "70-79  中等", "80-89  良好",
                                         "90-100 优秀" };
        for (i = 0; i < 5; i++) {
            double ratio = (st.count > 0)
                    ? (double)st.distribution[i] / (double)st.count : 0.0;
            printf("  %s  ", labels[i]);
            ui_bar(ratio, 30);
            printf(" %d 人 (%.0f%%)\n", st.distribution[i], ratio * 100.0);
        }
    }
    ui_pause();
}

/* 班级排名：按加权平均分降序，同分同名次 */
static void stats_flow_rank(Database *db)
{
    static const int   widths[] = { 6, 14, 12, 12, 8 };
    static const char *head[] = { "名次", "学号", "姓名",
                                  "加权平均分", "GPA" };
    int          id;
    StudentRank *ranks;
    size_t       count = 0;
    size_t       i;
    size_t       cap;
    char         term[TERM_LEN];

    ui_clear();
    ui_title("班级排名");

    if (ui_read_int("  班级编号（0=全部）: ", &id) != 0) {
        return;
    }
    term[0] = '\0';
    if (ui_read_line("  学期（形如 2026-2027-1，空=不限）: ",
                     term, sizeof term) != 0) {
        return;
    }
    if (id > 0 && cls_find(db, id) == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
        ui_pause();
        return;
    }

    cap = db->students.count;
    if (cap == 0) {
        printf("\n  暂无学生。\n");
        ui_pause();
        return;
    }
    ranks = calloc(cap, sizeof *ranks);
    if (ranks == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_MEMORY));
        ui_pause();
        return;
    }

    if (stats_class_rank(db, id, ranks, cap, &count, term) != STATUS_OK) {
        printf("\n  暂无成绩，无法排名。\n");
        free(ranks);
        ui_pause();
        return;
    }

    printf("\n");
    ui_row(head, widths, 5);
    ui_rule(widths, 5);

    for (i = 0; i < count; i++) {
        const Student *s = student_find(db, ranks[i].student_id);
        char           rank[16];
        char           avg[16];
        char           gpa[16];
        const char    *cells[5];

        snprintf(rank, sizeof rank, "%d", ranks[i].rank);
        snprintf(avg, sizeof avg, "%.2f", ranks[i].weighted_average);
        snprintf(gpa, sizeof gpa, "%.2f", ranks[i].gpa);

        cells[0] = rank;
        cells[1] = (s != NULL) ? s->student_no : "-";
        cells[2] = (s != NULL) ? s->name : "-";
        cells[3] = avg;
        cells[4] = gpa;

        ui_row(cells, widths, 5);

        if (!page_break(i + 1, count)) {
            printf("  已中止。\n");
            break;
        }
    }
    printf("\n  共 %zu 人参与排名。\n", count);
    free(ranks);
    ui_pause();
}

/* 统计报表子菜单 */
static void menu_stats(Database *db)
{
    static const char *items[] = { "课程统计", "班级统计", "班级排名" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("统计报表", items, 3);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: stats_flow_course(db); break;
        case 2: stats_flow_class(db);  break;
        case 3: stats_flow_rank(db);   break;
        default: break;
        }
    }
}

/* ---------------- 报表导出 ---------------- */

/* 导出学生成绩单 HTML */
static void export_flow_student(Database *db)
{
    Student *s;
    char     path[PATH_LEN];
    char     name[64];
    Status   st;

    ui_clear();
    ui_title("导出学生成绩单");

    s = prompt_student(db, "  学号: ");
    if (s == NULL) {
        ui_pause();
        return;
    }

    /* BR-15：文件名固定为 report_<学号>.html，放在 data/ 下 */
    snprintf(name, sizeof name, "report_%s.html", s->student_no);
    db_data_path(db, name, path, sizeof path);

    st = export_student_report(db, s->id, path, NULL);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "EXPORT_REPORT", s->student_no);
        printf("\n  已导出到 %s\n", path);
    } else {
        report("导出", st);
    }
    ui_pause();
}

/* 导出课程成绩 CSV */
static void export_flow_course(Database *db)
{
    Course *c;
    char    path[PATH_LEN];
    char    name[64];
    Status  st;

    ui_clear();
    ui_title("导出课程成绩");

    c = prompt_course(db, "  课程号: ");
    if (c == NULL) {
        ui_pause();
        return;
    }

    snprintf(name, sizeof name, "course_%s.csv", c->course_no);
    db_data_path(db, name, path, sizeof path);

    st = export_course_csv(db, c->id, path, NULL);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "EXPORT_CSV", c->course_no);
        printf("\n  已导出到 %s\n", path);
    } else {
        report("导出", st);
    }
    ui_pause();
}

/* 导出班级排名 HTML */
static void export_flow_class(Database *db)
{
    int     id;
    Class  *c;
    char    path[PATH_LEN];
    char    name[64];
    Status  st;

    ui_clear();
    ui_title("导出班级排名");

    if (ui_read_int("  班级编号: ", &id) != 0) {
        return;
    }
    c = cls_find(db, id);
    if (c == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_NOT_FOUND));
        ui_pause();
        return;
    }

    snprintf(name, sizeof name, "class_%d.html", c->id);
    db_data_path(db, name, path, sizeof path);

    st = export_class_rank_html(db, c->id, path, NULL);
    if (st == STATUS_OK) {
        audit_log(db, "admin", "EXPORT_RANK", c->name);
        printf("\n  已导出到 %s\n", path);
    } else {
        report("导出", st);
    }
    ui_pause();
}

/* 导出子菜单 */
static void menu_export(Database *db)
{
    static const char *items[] = { "学生成绩单（HTML）",
                                  "课程成绩（CSV）",
                                  "班级排名（HTML）" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("报表导出", items, 3);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: export_flow_student(db); break;
        case 2: export_flow_course(db);  break;
        case 3: export_flow_class(db);   break;
        default: break;
        }
    }
}

/* ---------------- 日志查询 ---------------- */

/*
 * 显示最近 LOG_TAIL 条审计记录（FR-17 / AC-63）。
 *
 * 用环形缓冲：只保留最后 N 行，不把整个文件读进内存。
 * 日志文件可能很大，一次读完既慢又占内存。
 */
static void log_flow_view(Database *db)
{
    char  path[PATH_LEN];
    char  ring[LOG_TAIL][LINE_LEN];
    char  line[LINE_LEN];
    FILE *fp;
    size_t total = 0;
    size_t i;

    ui_clear();
    ui_title("系统日志");

    db_data_path(db, "audit.log", path, sizeof path);
    fp = fopen(path, "r");
    if (fp == NULL) {
        printf("\n  暂无日志。\n");
        ui_pause();
        return;
    }

    /*
     * 环形缓冲：total 记录一共读了多少行，
     * 写入位置是 total % LOG_TAIL，超过容量后自动覆盖最旧的。
     * 这样内存里永远只有最后 LOG_TAIL 行。
     */
    while (fgets(line, sizeof line, fp) != NULL) {
        size_t slot = total % LOG_TAIL;
        size_t len = strlen(line);

        if (len > 0 && line[len - 1] == '\n') {
            line[len - 1] = '\0';
        }
        safe_strcpy(ring[slot], sizeof ring[slot], line);
        total++;
    }
    fclose(fp);

    if (total == 0) {
        printf("\n  暂无日志。\n");
        ui_pause();
        return;
    }

    /* 计算要从哪个位置开始显示 */
    {
        size_t shown = (total < LOG_TAIL) ? total : LOG_TAIL;
        size_t start = (total >= LOG_TAIL) ? (total % LOG_TAIL) : 0;

        printf("\n  最近 %zu 条（共 %zu 条）：\n", shown, total);
        printf("  ----------------------------------------\n");
        for (i = 0; i < shown; i++) {
            size_t idx = (start + i) % LOG_TAIL;
            printf("  %s\n", ring[idx]);
        }
    }
    ui_pause();
}

/* ---------------- 修改口令 ---------------- */

/*
 * 修改口令流程，管理员和学生共用（FR-11）。
 *
 * 校验旧口令、新口令至少 6 位、两次输入一致。
 * 成功后写审计日志。auth_change_password 只改内存，
 * 存盘由 main 在退出时统一做。
 */
void menu_change_password(Database *db, const User *user)
{
    char   old_pwd[64];
    char   new_pwd[64];
    char   again[64];
    Status st;

    ui_clear();
    ui_title("修改口令");

    if (ui_read_line("  原口令: ", old_pwd, sizeof old_pwd) != 0) {
        return;
    }
    if (ui_read_line("  新口令（至少 6 位）: ", new_pwd, sizeof new_pwd) != 0) {
        return;
    }
    if (ui_read_line("  再输一次: ", again, sizeof again) != 0) {
        return;
    }

    if (strlen(new_pwd) < 6) {
        printf("\n  新口令至少 6 位。\n");
        ui_pause();
        return;
    }
    if (strcmp(new_pwd, again) != 0) {
        printf("\n  两次输入不一致。\n");
        ui_pause();
        return;
    }

    st = auth_change_password(db, user->id, old_pwd, new_pwd);
    if (st == STATUS_OK) {
        audit_log(db, user->username, "CHANGE_PASSWORD", "修改口令成功");
        printf("\n  口令已修改。\n");
    } else {
        printf("\n  修改失败：%s\n", status_text(st));
    }
    ui_pause();
}

/* ---------------- 学生菜单 ---------------- */

/*
 * 学生只能看自己的数据。
 *
 * 所有查询都基于 user->ref_id（指向 students.id），
 * 不接受用户输入的学号，从根上杜绝「查别人」。
 */
static void stu_self_info(Database *db, const User *user)
{
    const Student *s;
    const Class   *c;

    ui_clear();
    ui_title("我的信息");

    s = student_find(db, user->ref_id);
    if (s == NULL) {
        printf("\n  未找到你的学生记录，请联系管理员。\n");
        ui_pause();
        return;
    }

    c = cls_find(db, s->class_id);

    printf("\n  学号:     %s\n", s->student_no);
    printf("  姓名:     %s\n", s->name);
    printf("  性别:     %s\n", s->gender);
    printf("  班级:     %s\n", (c != NULL) ? c->name : "-");
    printf("  专业:     %s\n", (c != NULL) ? c->major : "-");
    printf("  入学年份: %d\n", s->enroll_year);
    printf("  手机:     %s\n", s->phone[0] != '\0' ? s->phone : "-");
    printf("  邮箱:     %s\n", s->email[0] != '\0' ? s->email : "-");
    printf("  状态:     %s\n", s->active ? "在读" : "离校");
    ui_pause();
}

/* 我的成绩 */
static void stu_self_scores(Database *db, const User *user)
{
    ScoreList out;

    ui_clear();
    ui_title("我的成绩");

    score_list_init(&out);
    if (score_list_student(db, user->ref_id, &out) == STATUS_OK) {
        print_scores_by_student(db, &out);
    } else {
        printf("\n  暂无成绩。\n");
    }
    score_list_free(&out);
    ui_pause();
}

/* 我的统计：加权平均分、GPA、班内排名 */
static void stu_self_stats(Database *db, const User *user)
{
    const Student *s;
    double         weighted = 0.0;
    double         gpa = 0.0;
    StudentRank   *ranks;
    size_t         count = 0;
    size_t         i;
    size_t         cap;

    ui_clear();
    ui_title("我的统计");

    s = student_find(db, user->ref_id);
    if (s == NULL) {
        printf("\n  未找到你的学生记录，请联系管理员。\n");
        ui_pause();
        return;
    }

    if (stats_student_gpa(db, s->id, &weighted, &gpa, NULL) != STATUS_OK) {
        printf("\n  暂无成绩，无法统计。\n");
        ui_pause();
        return;
    }

    printf("\n  加权平均分: %.2f\n", weighted);
    printf("  GPA:        %.2f\n", gpa);

    /* 班内排名 */
    cap = db->students.count;
    if (cap == 0) {
        ui_pause();
        return;
    }
    ranks = calloc(cap, sizeof *ranks);
    if (ranks == NULL) {
        printf("\n  %s\n", status_text(STATUS_ERR_MEMORY));
        ui_pause();
        return;
    }

    if (stats_class_rank(db, s->class_id, ranks, cap, &count, NULL) == STATUS_OK) {
        for (i = 0; i < count; i++) {
            if (ranks[i].student_id == s->id) {
                printf("  班内排名:   第 %d 名（共 %zu 人）\n",
                       ranks[i].rank, count);
                break;
            }
        }
    }
    free(ranks);
    ui_pause();
}

/*
 * 学生主菜单（AC-10：只有 4 项，没有管理入口）。
 */
void menu_student(Database *db, const User *user)
{
    static const char *items[] = { "我的信息", "我的成绩",
                                  "我的统计", "修改口令" };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("学生菜单", items, 4);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: stu_self_info(db, user);      break;
        case 2: stu_self_scores(db, user);    break;
        case 3: stu_self_stats(db, user);     break;
        case 4: menu_change_password(db, user); break;
        default: break;
        }
    }
}

/* ---------------- 管理员菜单 ---------------- */

/*
 * 管理员主菜单（C-1）。
 *
 * 菜单逻辑全部在这里，main.c 只负责登录和分发。
 */
void menu_admin(Database *db, const User *user)
{
    static const char *items[] = {
        "学生管理", "班级管理", "课程管理", "成绩管理",
        "统计报表", "报表导出", "修改口令", "系统日志"
    };

    for (;;) {
        int c;

        ui_clear();
        c = ui_menu("管理员菜单", items, 8);
        if (c <= 0) {
            return;
        }
        switch (c) {
        case 1: menu_student_manage(db);     break;
        case 2: menu_class_manage(db);       break;
        case 3: menu_course_manage(db);      break;
        case 4: menu_score_manage(db);       break;
        case 5: menu_stats(db);              break;
        case 6: menu_export(db);             break;
        case 7: menu_change_password(db, user); break;
        case 8: log_flow_view(db);           break;
        default: break;
        }
    }
}



