"""Post a notice to the running StreetsOnline server's notice channel.

    python post_notice.py "Title" "Body text" [--hours 24] [--priority 1]

The notice shows up in the game's notice channel on every client (the exe's
"channel/notices" endpoint). A running server picks the change up on its next
request; with the server stopped it simply queues for the next start.

By default it writes to the same world.json the server uses (TW_DATA_DIR when
set, else the LocalServer folder). --dir overrides that, for a server whose
data directory lives elsewhere.

Last writer wins: post notices while the server is idle if you can.
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.normpath(os.path.join(HERE, "..")))

import world as worldmod  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("title")
    ap.add_argument("body")
    ap.add_argument("--hours", type=float, default=24, help="how long the notice stays up")
    ap.add_argument("--priority", type=int, default=1, help="0 = low, 1 = normal, 2 = high")
    ap.add_argument("--dir", default=None, help="server data directory (world.json location)")
    args = ap.parse_args()

    w = worldmod.World(args.dir) if args.dir else worldmod.WORLD
    nid = w.add_notice(args.title, args.body, priority=args.priority, hours=args.hours)
    print("posted notice %d: %r (%.0f h)" % (nid, args.title, args.hours))
    print("data dir: %s" % w.data_dir)


if __name__ == "__main__":
    main()