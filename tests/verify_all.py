# -*- coding: utf-8 -*-
"""
一条命令跑完全部验收：编译 -> 单元测试 -> 起服务 -> 接口测试 -> 关服务。

用法：
    python tests/verify_all.py            # 默认端口 8099
    python tests/verify_all.py 9001       # 指定端口

注意：接口测试会写入并清理临时数据，请确保没有另一个实例正在使用同一个 data/ 目录。
"""
import os
import subprocess
import sys
import time
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, "bin", "score_system.exe")
MAKE = "mingw32-make" if os.name == "nt" else "make"
PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
BASE = "http://127.0.0.1:%d" % PORT

ok = True
server = None


def step(title):
    print("\n=== %s ===" % title)


def run(cmd, env=None):
    """执行命令并原样转发输出；返回退出码。"""
    e = dict(os.environ)
    if env:
        e.update(env)
    p = subprocess.Popen(cmd, cwd=ROOT, env=e, shell=isinstance(cmd, str),
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    out = []
    for raw in p.stdout:
        line = raw.decode("utf-8", "replace").rstrip()
        out.append(line)
        print(line)
    p.wait()
    return p.returncode


def wait_ready(timeout=15):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with urllib.request.urlopen(BASE + "/api/ping", timeout=1) as r:
                if b"pong" in r.read():
                    return True
        except Exception:
            time.sleep(0.3)
    return False


def main():
    global ok, server

    step("1/5 编译")
    if not os.path.exists(EXE):
        print("(bin/ 下没有可执行文件，先完整编译)")
    rc = run([MAKE])
    if rc != 0:
        print("编译失败，终止")
        return 1

    step("2/5 单元测试")
    rc = run([MAKE, "test"])
    if rc != 0:
        ok = False
        print("单元测试未通过")

    step("3/5 启动服务（端口 %d）" % PORT)
    server = subprocess.Popen([EXE, "--web", "--port", str(PORT)], cwd=ROOT)
    if not wait_ready():
        print("服务未就绪，终止")
        return 1
    print("服务就绪：%s" % BASE)

    step("4/5 接口验收")
    rc = run([sys.executable, os.path.join("tests", "api_test.py")], env={"API_BASE": BASE})
    if rc != 0:
        ok = False

    step("5/5 统计基线比对")
    # 接口测试会写入并清理临时数据，数据指纹可能已变；变了脚本会返回 2 并说明不可比，
    # 这不是失败（FR-23 之前每次跑都可能如此），只有返回 1（字段真的变了）才算失败。
    rc = run([sys.executable, os.path.join("tests", "stats_baseline.py"), "--check"],
             env={"API_BASE": BASE})
    if rc == 1:
        ok = False
        print("统计结果与基线不一致")
    elif rc == 2:
        print("(基线不可比，已跳过；需要时用 --force 重建)")

    return 0 if ok else 1


if __name__ == "__main__":
    try:
        code = main()
    finally:
        if server is not None and server.poll() is None:
            server.terminate()
            try:
                server.wait(timeout=5)
            except Exception:
                server.kill()
            print("\n服务已停止")
    sys.exit(code)
