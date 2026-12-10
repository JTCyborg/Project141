#!/usr/bin/env python3
"""Safely import AI-worker changes from the newest isolated workspace and push them."""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path, PurePosixPath

BRANCH = "feature/bootstrap-architecture"
ROOTS = ("README.md", "docs/", "protocol/", "bootstrap/", "os/", "tests/")
EXTS = {".md", ".c", ".h", ".S", ".sh", ".py", ".yml", ".yaml", ".json", ".ld", ".conf", ".txt"}
MAX_FILE = 1024 * 1024
MAX_TOTAL = 10 * 1024 * 1024


def git(repo: Path, *args: str, check: bool = True) -> subprocess.CompletedProcess:
    result = subprocess.run(
        ["git", "-C", str(repo), *args],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE
    )
    if check and result.returncode:
        stdout = result.stdout.decode("utf-8", errors="replace").strip()
        stderr = result.stderr.decode("utf-8", errors="replace").strip()
        details = "\n".join(part for part in (stdout, stderr) if part)
        if not details:
            details = "(Git returned no diagnostic text; check hooks, signing, and repository configuration.)"
        raise RuntimeError(f"git {' '.join(args)} failed (exit {result.returncode}):\n{details}")
    return result


def allowed(rel: str) -> bool:
    p = PurePosixPath(rel)
    return (
        p.as_posix() == rel
        and not p.is_absolute()
        and ".." not in p.parts
        and "\\" not in rel
        and any(rel == root or rel.startswith(root) for root in ROOTS)
        and p.suffix in EXTS
        and not rel.startswith(("agent/", "ai-server/"))
    )


def newest_workspace(repo: Path) -> Path:
    prefix = repo.name + "-agent-work-"
    candidates = []
    for path in repo.parent.iterdir():
        if not path.is_dir() or not path.name.startswith(prefix):
            continue
        marker = path / ".project141-base-commit"
        if not marker.is_file():
            continue
        try:
            commit = marker.read_text(encoding="ascii").strip()
        except (OSError, UnicodeError):
            continue
        if len(commit) == 40 and all(c in "0123456789abcdefABCDEF" for c in commit):
            candidates.append(path)
    if not candidates:
        raise RuntimeError(
            "No safely importable AI workspace was found. Older workspaces without "
            "a .project141-base-commit marker are preserved but cannot be imported. "
            "Run Update-Project141.bat, then Run-Project141-AI-Worker.bat to create "
            "a fresh workspace before reverse synchronization."
        )
    return max(candidates, key=lambda p: p.stat().st_ctime)


def main() -> int:
    parser = argparse.ArgumentParser(description="Import and push Project141 AI worker changes")
    parser.add_argument("--repo", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--workspace", type=Path, help="Optional explicit worker workspace")
    args = parser.parse_args()

    repo = args.repo.resolve()
    if not (repo / ".git").exists() and git(repo, "rev-parse", "--is-inside-work-tree", check=False).returncode:
        raise RuntimeError(f"Not a Git repository: {repo}")

    branch = git(repo, "branch", "--show-current").stdout.decode().strip()
    if branch != BRANCH:
        raise RuntimeError(f"Wrong branch '{branch}'. Expected '{BRANCH}'. Nothing was changed.")

    workspace = (args.workspace or newest_workspace(repo)).resolve()
    expected_prefix = repo.name + "-agent-work-"
    if not workspace.is_dir() or not workspace.name.startswith(expected_prefix):
        raise RuntimeError(f"Workspace must be a Project141 worker folder named {expected_prefix}*: {workspace}")
    if workspace == repo or repo in workspace.parents:
        raise RuntimeError("The worker workspace must remain outside the repository.")

    base_marker = workspace / ".project141-base-commit"
    if not base_marker.is_file():
        raise RuntimeError(
            "This workspace has no source-commit marker and cannot be safely reverse-synced. "
            "Preserve it, create a NEW worker workspace from the current repository, and import "
            "only reviewed changes from the old workspace."
        )
    base_commit = base_marker.read_text(encoding="ascii").strip()
    if len(base_commit) != 40 or any(c not in "0123456789abcdef" for c in base_commit.lower()):
        raise RuntimeError("Invalid workspace source-commit marker; refusing import.")
    head_commit = git(repo, "rev-parse", "HEAD").stdout.decode().strip()
    if git(repo, "merge-base", "--is-ancestor", base_commit, head_commit, check=False).returncode:
        raise RuntimeError("Workspace base commit is not an ancestor of repository HEAD; refusing stale/diverged import.")

    print(f"Repository: {repo}")
    print(f"Branch:     {branch}")
    print(f"Workspace:  {workspace}")

    # Recover a previous run that copied and staged files but failed at commit.
    staged_raw = git(repo, "diff", "--cached", "--name-only", "-z").stdout
    staged_paths = [p.decode("utf-8") for p in staged_raw.split(b"\0") if p]
    if staged_paths:
        recovered: list[str] = []
        for rel in staged_paths:
            if not allowed(rel):
                raise RuntimeError(f"Staged file is outside the AI import allowlist; refusing recovery: {rel}")
            source = workspace / Path(*PurePosixPath(rel).parts)
            if not source.is_file() or source.is_symlink():
                raise RuntimeError(f"Staged file has no matching file in the workspace: {rel}")
            staged_blob = git(repo, "show", f":{rel}", check=False)
            if staged_blob.returncode or staged_blob.stdout != source.read_bytes():
                raise RuntimeError(f"Staged content differs from workspace; refusing recovery: {rel}")
            recovered.append(rel)

        print("Found files staged by the previous interrupted synchronization:")
        for rel in recovered:
            print("  " + rel)
        answer = input("\nRetry commit and push these staged AI files? [y/N]: ").strip().lower()
        if answer not in ("y", "yes"):
            print("Cancelled. Staged files and workspace were preserved.")
            return 0
        git(repo, "commit", "-m", "Import Project141 AI worker changes")
        git(repo, "push", "origin", BRANCH)
        print("\nSuccessfully pushed recovered AI worker changes to GitHub.")
        print(git(repo, "log", "-1", "--oneline").stdout.decode().strip())
        return 0

    print("Scanning for new or modified text files...")
    changes: list[tuple[str, Path, bool]] = []
    stale_conflicts: list[str] = []
    total = 0
    for source in workspace.rglob("*"):
        if not source.is_file() or source.is_symlink():
            continue
        rel = source.relative_to(workspace).as_posix()
        if not allowed(rel):
            continue
        size = source.stat().st_size
        if size > MAX_FILE:
            raise RuntimeError(f"Refusing oversized file ({size} bytes): {rel}")
        try:
            data = source.read_bytes()
            data.decode("utf-8")
        except (OSError, UnicodeDecodeError):
            continue

        head = git(repo, "show", f"HEAD:{rel}", check=False)
        base = git(repo, "show", f"{base_commit}:{rel}", check=False)
        tracked_at_head = head.returncode == 0
        tracked_at_base = base.returncode == 0
        if tracked_at_head:
            if data == head.stdout:
                continue
            # Compare the workspace file after Git's clean filters and EOL
            # normalization. This avoids reporting CRLF/LF-only changes as
            # import candidates and avoids copying no-op files into the repo.
            workspace_blob = git(repo, "hash-object", f"--path={rel}", str(source)).stdout.decode().strip()
            head_blob = git(repo, "rev-parse", f"HEAD:{rel}").stdout.decode().strip()
            if workspace_blob == head_blob:
                print(f"  SKIP normalized-identical: {rel} (same Git blob after clean filters)")
                continue

        target = repo / Path(*PurePosixPath(rel).parts)
        if tracked_at_head:
            if not tracked_at_base:
                raise RuntimeError(f"File was added to the repository after this workspace was created: {rel}")
            if head.stdout != base.stdout:
                stale_conflicts.append(rel)
                print(
                    f"  SKIP stale conflict: {rel} "
                    "(repository version is newer; workspace copy preserved)"
                )
                continue
            if not target.is_file() or git(repo, "diff", "--quiet", "HEAD", "--", rel, check=False).returncode:
                raise RuntimeError(f"Local repository file has its own changes; refusing to overwrite: {rel}")
        elif tracked_at_base:
            raise RuntimeError(f"Repository file was deleted after workspace creation: {rel}")
        elif target.exists():
            raise RuntimeError(f"Untracked file already exists in repository; refusing to overwrite: {rel}")

        total += size
        if total > MAX_TOTAL:
            raise RuntimeError(f"Changes exceed the {MAX_TOTAL} byte safety limit.")
        changes.append((rel, source, tracked_at_head))

    if stale_conflicts:
        print(f"\nSkipped {len(stale_conflicts)} stale file(s); newer repository versions were kept:")
        for rel in stale_conflicts:
            print("  " + rel)

    if not changes:
        if stale_conflicts:
            print("\nNo conflict-free AI changes remain to import. Nothing was overwritten or committed.")
            print("The old workspace is preserved; create a fresh worker workspace for further work.")
        else:
            print("No Git-visible changes found after clean filters and line-ending normalization.")
            print("Nothing was copied, committed, or pushed.")
        return 0

    print("\nFiles to import:")
    for rel, _, tracked in changes:
        print(f"  {'UPDATE' if tracked else 'NEW   '} {rel}")
    print(f"Total: {len(changes)} file(s), {total} bytes")
    if stale_conflicts:
        print("Stale conflicts will NOT be imported; the current repository versions remain untouched.")
    answer = input("\nCopy only these conflict-free files into the repository, commit, and push to GitHub? [y/N]: ").strip().lower()
    if answer not in ("y", "yes"):
        print("Cancelled. Repository and workspace were left unchanged.")
        return 0

    copied: list[str] = []
    for rel, source, _ in changes:
        target = repo / Path(*PurePosixPath(rel).parts)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        copied.append(rel)

    git(repo, "add", "--", *copied)
    staged_raw = git(repo, "diff", "--cached", "--name-only", "-z").stdout
    staged_paths = [p.decode("utf-8") for p in staged_raw.split(b"\0") if p]
    if not staged_paths:
        print("\nGit found no effective changes after applying its normalization and ignore rules.")
        print("No commit was created and nothing was pushed.")
        print("The repository and AI workspace were preserved.")
        return 0

    print("\\nFiles actually staged by Git:")
    for rel in staged_paths:
        print("  " + rel)
    message = "Import Project141 AI worker changes"
    git(repo, "commit", "-m", message)
    git(repo, "push", "origin", BRANCH)

    print("\\nSuccessfully pushed AI worker changes to GitHub.")
    print("Commit:")
    print(git(repo, "log", "-1", "--oneline").stdout.decode().strip())
    print("Files:")
    for rel in staged_paths:
        print("  " + rel)
    print("The worker workspace was preserved.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (RuntimeError, OSError, subprocess.SubprocessError) as exc:
        print(f"Project141 reverse sync error: {exc}", file=sys.stderr)
        raise SystemExit(1)
