# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

"""只读复核候选、目标分支、远端标签和下载制品。写入操作须另行授权。"""
import argparse
import json
from pathlib import Path
import subprocess

from release_assets import identity, require, verify

REPO = "synchronized/granit"


def output(*args):
    return subprocess.check_output(args, text=True, encoding="utf-8").strip()


def check_run(info, run):
    branch = run["head_branch"]
    require(run["path"] == ".github/workflows/candidate.yml" and
            run["event"] == "workflow_dispatch" and run["status"] == "completed" and
            run["conclusion"] == "success", "候选工作流未成功")
    require(run["head_repository"]["full_name"] == REPO and
            branch in ("main", "release/" + info["version"]) and
            run["head_sha"] == info["commit"] and str(run["id"]) == info["run"] and
            str(run["run_attempt"]) == info["attempt"], "验收对象、来源或尝试次数不符")


def check_refs(phase, info, refs, base, branch, ancestor):
    main = refs["refs/heads/main"]
    commit = info["commit"]
    tag = "refs/tags/v" + info["version"]
    if phase == "ff":
        require(branch == "release/" + info["version"], "快进需要候选分支验收")
        require(refs["refs/heads/" + branch] == commit, "候选已变化")
        require(main == base and main != commit and ancestor(base, commit), "主线已变化或不可快进")
    elif phase == "tag":
        require(main == commit, "main 未落在验收提交，需重新冻结并验收")
    else:
        require(refs.get(tag + "^{}", refs.get(tag)) == commit, "远端标签未指向验收提交")
        require(ancestor(commit, main), "验收提交不在主线")
    if phase in ("ff", "tag"):
        require(tag not in refs, "标签已存在，停止并检查远端状态")


def ancestor(older, newer):
    return subprocess.run(["git", "merge-base", "--is-ancestor", older, newer]).returncode == 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("phase", choices=["ff", "tag", "publish", "draft", "download"])
    parser.add_argument("directory", type=Path)
    for name in ("version", "commit", "run", "attempt", "trusted_digest"):
        parser.add_argument(name)
    parser.add_argument("--base", help="验收前冻结的 main 完整 SHA")
    args = parser.parse_args()
    info = identity(args.version, args.commit, args.run, args.attempt)
    require(output("git", "rev-parse", "HEAD") == args.commit, "请在验收提交上复核")
    require(not output("git", "status", "--porcelain"), "请使用干净工作树")
    subprocess.run(["cmake", "-DGRANIT_VERSION=" + args.version,
                    "-P", "scripts/check_release_docs.cmake"], check=True)
    run = json.loads(output("gh", "api", f"repos/{REPO}/actions/runs/{args.run}"))
    check_run(info, run)
    if args.phase in ("draft", "download"):
        tag = "v" + args.version
        release = json.loads(output("gh", "release", "view", tag, "--repo", REPO,
                                    "--json", "tagName,isDraft"))
        require(release["tagName"] == tag and release["isDraft"] == (args.phase == "draft"),
                "远端版本或草稿状态不符")
        # 使用新目录，避免旧附件掩盖本次发布缺失的文件。
        args.directory.mkdir()
        subprocess.run(["gh", "release", "download", tag,
                        "--repo", REPO, "--dir", str(args.directory)], check=True)
    verify(args.directory, info, args.trusted_digest)
    # 只查询远端，避免过期的跟踪分支。调用前 fetch 以供本地祖先检查。
    rows = output("git", "ls-remote", f"https://github.com/{REPO}.git",
                  "refs/heads/main", "refs/heads/release/" + args.version,
                  "refs/tags/v" + args.version, "refs/tags/v" + args.version + "^{}")
    refs = {ref: sha for sha, ref in (row.split() for row in rows.splitlines())}
    check_refs(args.phase, info, refs, args.base, run["head_branch"], ancestor)
    print(f"{args.phase} 只读核对通过，提交 {args.commit}。未修改远端。")


if __name__ == "__main__":
    main()
