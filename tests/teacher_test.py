# -*- coding: utf-8 -*-
"""教师课程与成绩权限验收。

先启动 Web 服务，再运行；API_BASE 可指定独立测试副本的地址。
写操作仅针对独立测试数据副本运行。
"""
import json
import os
import sys
import urllib.error
import urllib.request

BASE = os.environ.get("API_BASE", "http://127.0.0.1:8080").rstrip("/")
TEACHERS = {
    "王力": [("C001", 12)],
    "陈静": [("C002", 12)],
    "李强": [("C003", 12), ("C004", 12)],
    "赵敏": [("C005", 12)],
    "周红": [("C006", 12)],
}

passed = 0
failed = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print("[通过] " + name)
    else:
        failed += 1
        print("[失败] " + name + ("：" + detail if detail else ""))


def call(method, path, body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    data = json.dumps(body).encode("utf-8") if body is not None else None
    req = urllib.request.Request(BASE + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=8) as res:
            return res.status, json.loads(res.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, {}


def login(username, password):
    st, j = call("POST", "/api/login", {"username": username, "password": password})
    if st == 200 and j.get("ok"):
        return st, j["data"]["token"], j["data"]["user"]
    return st, None, j


def main():
    admin_token = student_token = None
    tokens = {}

    for name in TEACHERS:
        st, tok, user = login(name, "123456")
        check("教师可登录：" + name, st == 200 and tok is not None and user.get("role") == 3,
              str(st))
        if tok:
            tokens[name] = tok
    st, admin_token, user = login("admin", "admin123")
    check("管理员仍可登录", st == 200 and user.get("role") == 1, str(st))
    st, student_token, user = login("32619500001", "123456")
    check("学生仍可登录", st == 200 and user.get("role") == 2, str(st))

    for name, expected in TEACHERS.items():
        if name not in tokens:
            continue
        st, j = call("GET", "/api/teacher/overview", token=tokens[name])
        data = j.get("data") or {}
        actual = [(item["course"]["course_no"], len(item["scores"]))
                  for item in data.get("courses", [])]
        check("教师只看到本人任教课程：" + name, st == 200 and actual == expected,
              str(st) + " " + str(actual))
        check("教师姓名字段：" + name, data.get("teacher") == name, str(data.get("teacher")))
        check("汇总条数一致：" + name,
              data.get("total_courses") == len(expected) and
              data.get("total_scores") == sum(n for _, n in expected), str(data))
        for item in data.get("courses", []):
            check("课程归属正确：" + name + "/" + item["course"]["course_no"],
                  item["course"]["teacher"] == name)
            scores = item.get("scores", [])
            stats = item.get("stats")
            check("统计来自同一组成绩：" + name + "/" + item["course"]["course_no"],
                  isinstance(stats, dict) and stats.get("count") == len(scores))
            key_sets = [set(row.keys()) for row in scores]
            check("不含学生电话或邮箱：" + name + "/" + item["course"]["course_no"],
                  all("phone" not in keys and "email" not in keys for keys in key_sets))

    if admin_token:
        st, j = call("GET", "/api/teacher/overview", token=admin_token)
        check("管理员不能借用教师工作台", st == 403, str(st))
    if student_token:
        st, j = call("GET", "/api/teacher/overview", token=student_token)
        check("学生不能访问教师工作台", st == 403, str(st))
    st, j = call("GET", "/api/teacher/overview")
    check("未登录不能访问教师工作台", st == 401, str(st))

    tok = tokens.get("王力")
    if tok:
        st, j = call("POST", "/api/teacher/overview", {}, token=tok)
        check("教师工作台只接受 GET", st == 405, str(st))
        forbidden = [
            ("GET", "/api/students"),
            ("GET", "/api/classes"),
            ("GET", "/api/users"),
            ("GET", "/api/scores?student_id=1"),
            ("GET", "/api/stats/course/1"),
            ("GET", "/api/stats/student/1"),
            ("GET", "/api/stats/overview/1"),
            ("GET", "/api/backup/status"),
            ("GET", "/api/logs"),
            ("PUT", "/api/students/1", {"name": "越权"}),
            ("DELETE", "/api/students/1"),
            ("POST", "/api/classes", {"name": "越权班", "grade_year": 2026}),
            ("DELETE", "/api/classes/1"),
            ("PUT", "/api/courses/1", {"teacher": "越权"}),
            ("DELETE", "/api/courses/1"),
            ("POST", "/api/import/preview", {}),
            ("POST", "/api/import/commit", {}),
            ("POST", "/api/export/student/1", {}),
            ("POST", "/api/users/1/reset", {"password": "abcdef"}),
            ("POST", "/api/backup/restore", {}),
        ]
        for method, path, *rest in forbidden:
            body = rest[0] if rest else None
            st, j = call(method, path, body, token=tok)
            check("教师越权被拒：" + method + " " + path, st == 403, str(st))
        for method, path in [("GET", "/api/scores/history?student_no=32619500001"),
                             ("GET", "/api/scores?student_id=1"),
                             ("GET", "/api/stats/rank/1")]:
            st, j = call(method, path, token=tok)
            check("教师读不到通用接口：" + path, st in (403, 404), str(st))

        st, j = call("GET", "/api/courses?page_size=100", token=tok)
        courses = (j.get("data") or {}).get("items", [])
        check("教师课程列表只含本人课程", st == 200 and
              all(c.get("teacher") == "王力" for c in courses) and
              [c.get("course_no") for c in courses] == ["C001"], str(j))
        st, j = call("GET", "/api/scores?course_id=1", token=tok)
        check("教师能读取本人课程成绩", st == 200, str(st))
        st, j = call("GET", "/api/scores/sheet?course_id=1", token=tok)
        check("教师能读取本人课程成绩表", st == 200, str(st))
        st, j = call("GET", "/api/scores?course_id=2", token=tok)
        check("教师不能读取他人课程成绩", st == 403, str(st))
        st, j = call("GET", "/api/scores/sheet?course_id=2", token=tok)
        check("教师不能读取他人课程成绩表", st == 403, str(st))

        st, j = call("GET", "/api/teacher/students?page_size=100", token=tok)
        rows = (j.get("data") or {}).get("items", [])
        teacher_scores = (call("GET", "/api/scores?course_id=1", token=tok)[1]
                          .get("data") or {}).get("items", [])
        expected_ids = {r.get("student_id") for r in teacher_scores}
        check("教师学生名单仅含本人课程成绩学生", st == 200 and
              {r.get("id") for r in rows} == expected_ids and
              (j.get("data") or {}).get("total") == len(expected_ids), str(j))
        check("教师学生名单返回个人信息字段", st == 200 and all(
            {"student_no", "name", "gender", "class_id", "class_name", "enroll_year",
             "phone", "email", "active"}.issubset(r) for r in rows), str(j))
        st, j = call("POST", "/api/teacher/students", {}, token=tok)
        check("教师学生名单只接受 GET", st == 405, str(st))

    print("\n==== 结果 ====")
    print("通过 %d 项，失败 %d 项" % (passed, failed))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
