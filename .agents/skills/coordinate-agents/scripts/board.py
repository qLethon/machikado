"""Local coordination board for agents sharing a Git repository."""

import argparse
import json
import os
from pathlib import Path
import sqlite3
import subprocess
import sys
from contextlib import closing


def arguments():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--actor", default=os.environ.get("CODEX_THREAD_ID"),
                        help="Unique participant name (default: CODEX_THREAD_ID)")
    commands = parser.add_subparsers(dest="command", required=True)
    read = commands.add_parser("read", help="Read active assignments and messages")
    read.add_argument("--after", type=int, help="Return all new messages after this read cursor")
    post = commands.add_parser("post", help="Announce work, send a note, or finish")
    post.add_argument("kind", choices=["start", "note", "done"])
    post.add_argument("message")
    post.add_argument("--path", action="append", default=[], help="Affected path (repeatable)")
    post.add_argument("--to", help="Address a note to one actor")
    args = parser.parse_args()
    if not args.actor or not args.actor.strip():
        parser.error("Set --actor to a unique name when CODEX_THREAD_ID is unavailable")
    if args.command == "post":
        if not args.message.strip():
            parser.error("The message must contain text")
        if args.to is not None and (args.kind != "note" or not args.to.strip()):
            parser.error("--to requires a note and a recipient")
    return args


def entry(row):
    event = dict(row)
    event["paths"] = json.loads(event["paths"])
    return event


def read_board(db, actor, after):
    # Status, messages and cursor must describe the same instant even while another agent posts.
    db.execute("BEGIN")
    cursor = db.execute("SELECT COALESCE(MAX(id), 0) FROM events").fetchone()[0]
    active = db.execute("""
        SELECT * FROM events WHERE kind='start' AND id IN (
            SELECT MAX(id) FROM events WHERE kind IN ('start','done') GROUP BY actor
        ) ORDER BY id
    """)
    visible = "SELECT * FROM events WHERE (recipient IS NULL OR recipient=? OR actor=?)"
    if after is None:
        recent = db.execute(visible + " ORDER BY id DESC LIMIT 40", (actor, actor)).fetchall()[::-1]
    else:
        recent = db.execute(visible + " AND id>? ORDER BY id", (actor, actor, after)).fetchall()
    return {"actor": actor, "cursor": cursor, "active": [entry(r) for r in active],
            "events": [entry(r) for r in recent]}


def run(args):
    result = subprocess.run(
        ["git", "rev-parse", "--path-format=absolute", "--git-common-dir", "--show-toplevel"],
        capture_output=True, encoding="utf-8",
    )
    if result.returncode:
        raise ValueError("Run the board from a Git working tree")
    common_dir, worktree = result.stdout.splitlines()
    with closing(sqlite3.connect(Path(common_dir) / "codex-agent-board.sqlite3", timeout=15)) as db:
        db.row_factory = sqlite3.Row
        db.execute("""
            CREATE TABLE IF NOT EXISTS events (
                id INTEGER PRIMARY KEY, utc TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ','now')),
                actor TEXT NOT NULL, worktree TEXT NOT NULL, kind TEXT NOT NULL,
                recipient TEXT, paths TEXT NOT NULL, message TEXT NOT NULL
            )
        """)
        if args.command == "read":
            return read_board(db, args.actor, args.after)
        with db:
            event = db.execute(
                "INSERT INTO events(actor,worktree,kind,recipient,paths,message) VALUES(?,?,?,?,?,?)",
                (args.actor, worktree, args.kind, args.to, json.dumps(args.path), args.message),
            )
        return {"posted": event.lastrowid, "actor": args.actor}


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        print(json.dumps(run(arguments()), ensure_ascii=False, indent=2))
    except (OSError, ValueError, sqlite3.Error) as error:
        sys.exit(f"Coordination board: {error}")
