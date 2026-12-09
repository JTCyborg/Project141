#!/usr/bin/env python3
"""Isolated Project141 development worker; only applies bounded text changes."""
from __future__ import annotations
import argparse, datetime, hashlib, json, os, shutil, subprocess, sys, urllib.error, urllib.request
from pathlib import Path, PurePosixPath

ROOTS=("README.md","docs/","protocol/","bootstrap/","os/","tests/")
EXTS={".md",".c",".h",".S",".sh",".py",".yml",".yaml",".json",".ld",".conf",".txt"}

def request(url, body):
    req=urllib.request.Request(url,data=json.dumps(body,ensure_ascii=False).encode(),
        headers={"Content-Type":"application/json","Accept":"application/json"},method="POST")
    try:
        with urllib.request.urlopen(req,timeout=360) as r: value=json.loads(r.read(4*1024*1024))
    except urllib.error.HTTPError as e: raise RuntimeError(f"gateway HTTP {e.code}: {e.read(4096).decode(errors='replace')}") from e
    if not isinstance(value,dict): raise RuntimeError("invalid gateway response")
    return value

def allowed(name):
    p=PurePosixPath(name)
    return (p.as_posix()==name and not p.is_absolute() and ".." not in p.parts and "\\" not in name
        and any(name==r or name.startswith(r) for r in ROOTS) and p.suffix in EXTS
        and not name.startswith(("agent/","ai-server/")))

def main():
    ap=argparse.ArgumentParser(description="Project141 isolated AI development worker")
    ap.add_argument("--server",default=os.getenv("PROJECT141_SERVER","http://127.0.0.1:8787"))
    ap.add_argument("--source",type=Path,default=Path.cwd())
    ap.add_argument("--workspace",type=Path,help="new isolated copy; defaults to a timestamped sibling of the source")
    ap.add_argument("--iterations",type=int,default=3)
    ap.add_argument("--goal",default="Using the supplied repository files, create bootstrap/AGENT-IMPLEMENTATION-PLAN.md. This document must turn the existing Project141 architecture and Agent API v1 into a concrete, dependency-ordered implementation plan for the native x86-64 bootstrap agent: runtime constraints, boot handoff, network prerequisites, HTTP/TLS transport, session protocol, bounded job/patch exchange, build/test feedback, persistence/recovery, security boundaries, and measurable acceptance tests. Clearly separate existing code from proposed work. Do not merely say files are inaccessible. Return the complete new Markdown file and no unrelated edits.")
    args=ap.parse_args()
    if not 1<=args.iterations<=10: ap.error("--iterations must be 1..10")
    src=args.source.resolve()\n    dst=(args.workspace.resolve() if args.workspace else src.parent/(src.name+"-agent-work-"+datetime.datetime.now().strftime("%Y%m%d-%H%M%S")))
    if not src.is_dir() or dst==src or src in dst.parents or dst in src.parents or dst.exists():
        raise RuntimeError("source must exist and workspace must be a new separate directory")
    dst.parent.mkdir(parents=True,exist_ok=True)
    # IDE indexes and caches can be locked by Visual Studio; they are not source.
    ignored=shutil.ignore_patterns(
        ".git",".vs",".idea",".pytest_cache","__pycache__",".venv","venv",
        "node_modules","*.pyc","*.pyo","*.vsidx"
    )
    staging=dst.with_name(dst.name+".copying")
    if staging.exists(): raise RuntimeError(f"unfinished copy exists; remove it first: {staging}")
    try:
        shutil.copytree(src,staging,ignore=ignored)
        base_commit=subprocess.run(["git","-C",str(src),"rev-parse","HEAD"],
            capture_output=True,text=True,check=True).stdout.strip()
        if len(base_commit)!=40: raise RuntimeError("could not identify source Git commit")
        (staging/".project141-base-commit").write_text(base_commit+"\n",encoding="ascii")
        os.replace(staging,dst)
    except Exception:
        if staging.exists(): shutil.rmtree(staging,ignore_errors=True)
        raise
    if (dst/"build"/"out").exists(): shutil.rmtree(dst/"build"/"out")
    base=args.server.rstrip("/")
    sidata=request(base+"/v1/sessions",{"device_id":"worker-"+hashlib.sha256(str(dst).encode()).hexdigest()[:16],
        "inventory":{"agent_type":"host_development_worker","target_hardware":{"status":"not_probed"},"workspace_mode":"isolated_copy"}})
    sid,token=sidata.get("session_id"),sidata.get("session_token")
    if not isinstance(sid,str) or not isinstance(token,str): raise RuntimeError("session credentials missing")
    for n in range(1,args.iterations+1):
        manifest=[]; total=0
        # Small, deliberately selected context: this 4B local model performs better
        # with the mission and native-agent contract than with a dump of the whole tree.
        priority=("README.md","docs/ARCHITECTURE.md","bootstrap/README.md","protocol/AGENT-API-v1.md")
        for rel in priority:
            f=dst/Path(*PurePosixPath(rel).parts)
            if not f.is_file() or not allowed(rel) or f.stat().st_size>32768: continue
            try: data=f.read_text(encoding="utf-8")
            except (UnicodeError,OSError): continue
            size=len(data.encode("utf-8"))
            manifest.append({"path":rel,"content":data}); total+=size
        if not manifest:
            raise RuntimeError("workspace manifest is empty; no eligible source/documentation files were found")
        print(f"Workspace manifest: {len(manifest)} files, {total} UTF-8 bytes")
        print("Manifest files:", ", ".join(item["path"] for item in manifest))
        result=request(base+"/v1/agent/iteration",{"session_id":sid,"session_token":token,"goal":args.goal,"workspace_manifest":manifest})
        task=result.get("iteration")
        if not isinstance(task,dict): raise RuntimeError("model did not return an iteration")
        print(f"\n=== Iteration {n}/{args.iterations} ===\n{task.get('summary','')}")
        changed=[]
        for item in task.get("files",[]):
            name,body=item["path"],item["content"]
            if not allowed(name) or not isinstance(body,str) or len(body.encode())>65536: raise RuntimeError("model change rejected by worker")
            target=(dst/Path(*PurePosixPath(name).parts)).resolve()
            if dst not in target.parents: raise RuntimeError("path escaped workspace")
            target.parent.mkdir(parents=True,exist_ok=True)
            tmp=target.with_name(target.name+".p141-tmp"); tmp.write_text(body,encoding="utf-8",newline="")
            os.replace(tmp,target); changed.append(name)
        print("Changed files:",", ".join(changed) if changed else "(none)")
        outcomes=[]
        for job in task.get("jobs",[]):
            if job=="python-tests":
                cmd=[sys.executable,"-m","unittest","discover","-s","tests","-p","test_*.py"]
            elif job=="wsl-build":
                if os.name=="nt":
                    import shlex
                    wslpath=subprocess.run(["wsl.exe","wslpath","-u",str(dst)],capture_output=True,text=True,timeout=15,check=True).stdout.strip()
                    cmd=["wsl.exe","bash","-lc","cd "+shlex.quote(wslpath)+" && make"]
                else: cmd=["bash","-lc","make"]
            else: raise RuntimeError("non-allow-listed job rejected: "+str(job))
            try:
                p=subprocess.run(cmd,cwd=dst,capture_output=True,text=True,timeout=600)
                outcome={"job":job,"returncode":p.returncode,"output":(p.stdout+"\n"+p.stderr)[-20000:]}
            except subprocess.TimeoutExpired as e:
                outcome={"job":job,"returncode":124,"output":str(e)[-20000:]}
            outcomes.append(outcome); print(f"\n[{job}] exit={outcome['returncode']}\n{outcome['output']}")
        request(base+"/v1/agent/report",{"session_id":sid,"session_token":token,
            "report":{"event":"iteration_complete","iteration":n,"changed_files":changed,"jobs":outcomes}})
        if not changed and not outcomes:
            raise RuntimeError("model returned no source changes and no validation jobs; refusing to report a successful iteration")
        if any(x["returncode"] for x in outcomes):
            args.goal+="\nRepair the previous failed checks. Results: "+json.dumps(outcomes,ensure_ascii=False)
    print("\nWorkspace preserved:",dst)
    print("Source checkout was not modified. Review workspace changes before merging.")
    return 0

if __name__=="__main__":
    try: raise SystemExit(main())
    except (RuntimeError,OSError,subprocess.SubprocessError) as e:
        print("Project141 worker error:",e,file=sys.stderr); raise SystemExit(1)
