#include <string.h>

#include "course.h"
#include "utils.h"

/* 模块负责人：组员 B */

static int next_id(const Database *db)
{
    int max = 0;
    size_t i;

    for (i = 0; i < db->courses.count; i++) {
        if (db->courses.items[i].id > max) {
            max = db->courses.items[i].id;
        }
    }
    return max + 1;
}

/* 学期格式：2026-2027-1，允许最后一位 1~3 */
static int term_valid(const char *term)
{
    int i;

    if (term == NULL || strlen(term) != 11) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        if (term[i] < '0' || term[i] > '9') {
            return 0;
        }
    }
    if (term[4] != '-') {
        return 0;
    }
    for (i = 5; i < 9; i++) {
        if (term[i] < '0' || term[i] > '9') {
            return 0;
        }
    }
    if (term[9] != '-') {
        return 0;
    }
    return (term[10] >= '1' && term[10] <= '3');
}

Course *course_find(Database *db, int id)
{
    size_t i;

    if (db == NULL) {
        return NULL;
    }
    for (i = 0; i < db->courses.count; i++) {
        if (db->courses.items[i].id == id) {
            return &db->courses.items[i];
        }
    }
    return NULL;
}

Course *course_find_no(Database *db, const char *course_no)
{
    size_t i;

    if (db == NULL || course_no == NULL) {
        return NULL;
    }
    for (i = 0; i < db->courses.count; i++) {
        if (strcmp(db->courses.items[i].course_no, course_no) == 0) {
            return &db->courses.items[i];
        }
    }
    return NULL;
}

Status course_validate(const Database *db, const Course *c, int ignore_id)
{
    size_t i;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    if (!valid_code(c->course_no)) {
        return STATUS_ERR_INVALID;
    }
    if (!valid_name(c->name)) {
        return STATUS_ERR_INVALID;
    }
    if (c->credit < 0.5 || c->credit > 20.0) {
        return STATUS_ERR_INVALID;
    }
    if (c->hours < 0 || c->hours > 300) {
        return STATUS_ERR_INVALID;
    }
    if (!term_valid(c->term)) {
        return STATUS_ERR_INVALID;
    }
    if (c->category != CATEGORY_REQUIRED && c->category != CATEGORY_ELECTIVE) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->courses.count; i++) {
        const Course *o = &db->courses.items[i];
        if (o->id == ignore_id) {
            continue;
        }
        if (strcmp(o->course_no, c->course_no) == 0) {
            return STATUS_ERR_DUPLICATE;
        }
    }
    return STATUS_OK;
}

Status course_add(Database *db, Course *c)
{
    Status st;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    st = course_validate(db, c, 0);
    if (st != STATUS_OK) {
        return st;
    }
    c->id = next_id(db);
    if (course_list_push(&db->courses, c) != 0) {
        return STATUS_ERR_MEMORY;
    }
    return STATUS_OK;
}

Status course_update(Database *db, const Course *c)
{
    Status st;
    size_t i;

    if (db == NULL || c == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->courses.count; i++) {
        if (db->courses.items[i].id == c->id) {
            break;
        }
    }
    if (i == db->courses.count) {
        return STATUS_ERR_NOT_FOUND;
    }
    st = course_validate(db, c, c->id);
    if (st != STATUS_OK) {
        return st;
    }
    db->courses.items[i] = *c;
    return STATUS_OK;
}

Status course_remove(Database *db, int id)
{
    size_t i;
    size_t idx = 0;
    int found = 0;

    if (db == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->courses.count; i++) {
        if (db->courses.items[i].id == id) {
            idx = i;
            found = 1;
            break;
        }
    }
    if (!found) {
        return STATUS_ERR_NOT_FOUND;
    }

    /* 引用检查：该课还有成绩时不许删 */
    for (i = 0; i < db->scores.count; i++) {
        if (db->scores.items[i].course_id == id) {
            return STATUS_ERR_STATE;
        }
    }

    if (idx + 1 < db->courses.count) {
        memmove(&db->courses.items[idx], &db->courses.items[idx + 1],
                (db->courses.count - idx - 1) * sizeof(Course));
    }
    db->courses.count--;
    return STATUS_OK;
}

Status course_list(const Database *db, const char *keyword,
                   const char *term, CourseList *out)
{
    size_t i;

    if (db == NULL || out == NULL) {
        return STATUS_ERR_INVALID;
    }
    for (i = 0; i < db->courses.count; i++) {
        const Course *c = &db->courses.items[i];
        int hit = 1;

        if (term != NULL && term[0] != '\0' && strcmp(c->term, term) != 0) {
            continue;
        }
        if (keyword != NULL && keyword[0] != '\0') {
            hit = (strstr(c->course_no, keyword) != NULL) ||
                  (strstr(c->name, keyword) != NULL) ||
                  (strstr(c->teacher, keyword) != NULL);
        }
        if (!hit) {
            continue;
        }
        if (course_list_push(out, c) != 0) {
            return STATUS_ERR_MEMORY;
        }
    }
    return STATUS_OK;
}
