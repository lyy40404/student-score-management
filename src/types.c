#include <stdlib.h>
#include "types.h"

/*
 * 五个实体各有一份动态数组。扩容逻辑相同，抽成一个 static 函数，
 * 每份 push 只负责把自己的元素拷进去。
 */
static int list_reserve(void **items, size_t *capacity,
                        size_t need, size_t elem_size)
{
    size_t cap;
    void *p;

    if (need <= *capacity) {
        return 0;
    }
    cap = (*capacity == 0) ? 8 : (*capacity * 2);
    while (cap < need) {
        cap *= 2;
    }
    p = realloc(*items, cap * elem_size);
    if (p == NULL) {
        return -1;
    }
    *items = p;
    *capacity = cap;
    return 0;
}

void class_list_init(ClassList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

int class_list_push(ClassList *list, const Class *item)
{
    if (list_reserve((void **)&list->items, &list->capacity,
                     list->count + 1, sizeof(Class)) != 0) {
        return -1;
    }
    list->items[list->count++] = *item;
    return 0;
}

void class_list_free(ClassList *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void student_list_init(StudentList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

int student_list_push(StudentList *list, const Student *item)
{
    if (list_reserve((void **)&list->items, &list->capacity,
                     list->count + 1, sizeof(Student)) != 0) {
        return -1;
    }
    list->items[list->count++] = *item;
    return 0;
}

void student_list_free(StudentList *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void course_list_init(CourseList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

int course_list_push(CourseList *list, const Course *item)
{
    if (list_reserve((void **)&list->items, &list->capacity,
                     list->count + 1, sizeof(Course)) != 0) {
        return -1;
    }
    list->items[list->count++] = *item;
    return 0;
}

void course_list_free(CourseList *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void score_list_init(ScoreList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

int score_list_push(ScoreList *list, const Score *item)
{
    if (list_reserve((void **)&list->items, &list->capacity,
                     list->count + 1, sizeof(Score)) != 0) {
        return -1;
    }
    list->items[list->count++] = *item;
    return 0;
}

void score_list_free(ScoreList *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void user_list_init(UserList *list)
{
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

int user_list_push(UserList *list, const User *item)
{
    if (list_reserve((void **)&list->items, &list->capacity,
                     list->count + 1, sizeof(User)) != 0) {
        return -1;
    }
    list->items[list->count++] = *item;
    return 0;
}

void user_list_free(UserList *list)
{
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}
