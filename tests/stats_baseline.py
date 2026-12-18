# -*- coding: utf-8 -*-
"""统计基线：把当前"不传学期"的统计结果固化下来，作为 FR-23 的回归红线。

用法（服务需已启动，与 api_test.py 一致）：

    python tests/stats_baseline.py            # 采集并写入 tests/baseline_stats.json
    python tests/stats_baseline.py --check    # 重新采集并与基线逐字段比对
    python tests/stats_baseline.py --force    # 覆盖已存在的基线（数据有意变更时才用）

为什么要它：FR-23 给四个统计函数加 term 参数后，"不传 term 结果必须与改动前完全一致"。
少算一条成绩、名次错位这类偏差，只看平均分往往看不出来，必须逐字段对。

基线里同时记数据指纹（三张 TSV 的行数与 sha1）：指纹对不上就说明不是同一份数据，
这时比对结果没有意义，脚本会明确提示而不是报一堆"失败"。
"""
import hashlib
import json
import os
import sys
import urllib.error
import urllib.request

BASE = os.environ.get("API_BASE", "http://127.0.0.1:8080")
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BASELINE = os.path.join(HERE, "baseline_stats.json")


def call(method, path, body=None, token=None):
    url = BASE + path
    data = None
    headers = {}
    if body is not None:
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json"
    if token:
        headers["Authorization"] = "Bearer " + token
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=8) as r:
            return r.status, json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        try:
            return e.code, json.loads(e.read().decode("utf-8"))
        except Exception:
            return e.code, None


def data_fingerprint():
    """三张主表的行数与 sha1，用来确认两次采集面对的是同一份数据。"""
    out = {}
    for name in ("students.tsv", "courses.tsv", "scores.tsv"):
        path = os.path.join(ROOT, "data", name)
        try:
            with open(path, "rb") as f:
                raw = f.read()
        except OSError:
            out[name] = {"rows": None, "sha1": None}
            continue
        rows = sum(1 for ln in raw.split(b"\n") if ln and not ln.startswith(b"#"))
        out[name] = {"rows": rows, "sha1": hashlib.sha1(raw).hexdigest()}
    return out


def collect(token):
    """把四类统计接口逐个取一遍；404（无成绩）也记下来，它同样是行为的一部分。"""
    snap = {}

    def get(path):
        st, j = call("GET", path, token=token)
        if st == 200 and j and j.get("ok"):
            return j["data"]
        msg = ""
        if j and isinstance(j, dict) and j.get("error"):
            msg = j["error"].get("message", "")
        return {"__http__": st, "__error__": msg}

    st, j = call("GET", "/api/courses?page=1&page_size=500", token=token)
    courses = j["data"]["items"] if st == 200 else []
    st, j = call("GET", "/api/classes?page=1&page_size=500", token=token)
    classes = j["data"]["items"] if st == 200 else []
    st, j = call("GET", "/api/students?page=1&page_size=500", token=token)
    students = j["data"]["items"] if st == 200 else []

    snap["course"] = {}
    for c in courses:
        snap["course"][str(c["id"])] = get("/api/stats/course/%d" % c["id"])

    snap["class"] = {}
    for cid in [0] + [c["id"] for c in classes]:
        snap["class"][str(cid)] = get("/api/stats/class/%d" % cid)

    snap["rank"] = {}
    for cid in [0] + [c["id"] for c in classes]:
        snap["rank"][str(cid)] = get("/api/stats/rank/%d" % cid)

    snap["student"] = {}
    for s in students:
        snap["student"][str(s["id"])] = get("/api/stats/student/%d" % s["id"])

    return snap


def diff(expected, actual, path, out):
    """递归比对，把差异写成「路径: 期望 != 实际」，方便直接定位到字段。"""
    if isinstance(expected, dict) and isinstance(actual, dict):
        for k in sorted(set(expected) | set(actual)):
            if k not in expected:
                out.append("%s.%s: 基线无此字段，实际有" % (path, k))
            elif k not in actual:
                out.append("%s.%s: 基线有，实际缺失" % (path, k))
            else:
                diff(expected[k], actual[k], "%s.%s" % (path, k), out)
        return
    if isinstance(expected, list) and isinstance(actual, list):
        if len(expected) != len(actual):
            out.append("%s: 条数 %d != %d" % (path, len(expected), len(actual)))
        for i in range(min(len(expected), len(actual))):
            diff(expected[i], actual[i], "%s[%d]" % (path, i), out)
        return
    if expected != actual:
        out.append("%s: %r != %r" % (path, expected, actual))


def login():
    st, j = call("POST", "/api/login", {"username": "admin", "password": "admin123"})
    if st != 200 or not j or not j.get("ok"):
        print("登录失败（HTTP %d）：请先启动服务 %s" % (st, BASE))
        sys.exit(2)
    return j["data"]["token"]


def main():
    args = sys.argv[1:]
    check = "--check" in args
    force = "--force" in args

    token = login()
    snap = {"data": collect(token), "fingerprint": data_fingerprint()}

    if not check:
        if os.path.exists(BASELINE) and not force:
            print("基线已存在：%s" % BASELINE)
            print("数据有意变更时用 --force 覆盖；只想验证现状请用 --check。")
            sys.exit(1)
        with open(BASELINE, "w", encoding="utf-8") as f:
            json.dump(snap, f, ensure_ascii=False, indent=1, sort_keys=True)
        total = sum(len(v) for v in snap["data"].values())
        print("已写入基线：%s（%d 项统计结果）" % (BASELINE, total))
        for name, v in snap["fingerprint"].items():
            print("  %-14s %s 行  sha1=%s" % (name, v["rows"], v["sha1"][:12]))
        return

    if not os.path.exists(BASELINE):
        print("没有基线可比对，请先跑一次不带参数的采集。")
        sys.exit(2)
    with open(BASELINE, encoding="utf-8") as f:
        base = json.load(f)

    if base.get("fingerprint") != snap["fingerprint"]:
        print("数据指纹与基线不一致，比对结果不可信（data/ 被改过）。")
        print("  基线：%s" % json.dumps(base.get("fingerprint"), ensure_ascii=False))
        print("  当前：%s" % json.dumps(snap["fingerprint"], ensure_ascii=False))
        sys.exit(2)

    out = []
    diff(base["data"], snap["data"], "stats", out)

    if out:
        print("与基线不一致 %d 处：" % len(out))
        for line in out[:40]:
            print("  " + line)
        if len(out) > 40:
            print("  …（还有 %d 处）" % (len(out) - 40))
        sys.exit(1)

    total = sum(len(v) for v in snap["data"].values())
    print("与基线完全一致（%d 项统计结果，数据指纹相同）" % total)


if __name__ == "__main__":
    main()
