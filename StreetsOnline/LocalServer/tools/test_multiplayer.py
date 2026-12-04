"""End-to-end StreetsOnline test: two players, one server.

    python test_multiplayer.py [--port 8443]

Boots the real server against a throwaway data dir, then drives two logged-in
clients over HTTPS the way the game does: log in, claim turf sites, see each
other on the world map, raid, get raided, befriend, message, form a triad.
Exits 0 when every check passes, 1 otherwise.
"""
import argparse
import http.cookiejar
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, ".."))
sys.path.insert(0, ROOT)

CTX = ssl.create_default_context()
CTX.check_hostname = False
CTX.verify_mode = ssl.CERT_NONE


class Client:
    """One logged-in game client: a cookie jar plus the two calls the game makes."""

    def __init__(self, port, username):
        self.jar = http.cookiejar.CookieJar()
        self.opener = urllib.request.build_opener(
            urllib.request.HTTPSHandler(context=CTX),
            urllib.request.HTTPCookieProcessor(self.jar))
        self.base = "https://127.0.0.1:%d" % port
        body = json.dumps({"username": username, "password": "x"}).encode()
        req = urllib.request.Request(self.base + "/login/api/v1/acceptcredentials",
                                     data=body, method="POST")
        with self.opener.open(req, timeout=10) as r:
            self.login = json.loads(r.read())
        assert any(c.name == "connect.sid" for c in self.jar), "no session cookie"

    def call(self, method, path, body=None):
        url = self.base + "/" + path
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(url, data=data, method=method)
        req.add_header("Content-Type", "application/json")
        with self.opener.open(req, timeout=15) as r:
            return json.loads(r.read())

    def get(self, path):
        return self.call("GET", path)

    def post(self, path, body=None):
        return self.call("POST", path, body if body is not None else {})

    # -- the game's own calls ------------------------------------------------
    def opponents(self):
        return self.get("game/api/v1/playerdata/opponents")

    def bags(self):
        return self.get("game/api/v1/playerdata/serializedplayerdata/8191")

    def name(self):
        return self.bags()["PlayerDataBag"]["Name"]

    def player_id(self):
        return self.bags()["PlayerDataBag"]["PlayerDataID"]

    def dirty(self):
        return int(float(self.bags()["CurrencyBag"]["DirtyMoney"]))


def wait_for_port(port, proc, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError("server exited early: %s" % proc.stdout.read()[-2000:]
                               if proc.stdout else "no output")
        try:
            with urllib.request.urlopen("https://127.0.0.1:%d/game/api/v1/playerdata/facetiers" % port,
                                        context=CTX, timeout=2) as r:
                r.read()
            return True
        except Exception:
            time.sleep(0.25)
    raise RuntimeError("server did not come up on port %d" % port)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8443)
    args = ap.parse_args()

    data_dir = tempfile.mkdtemp(prefix="tw-so-")
    env = dict(os.environ, TW_DATA_DIR=data_dir)
    proc = subprocess.Popen(
        [sys.executable, os.path.join(ROOT, "server.py"),
         "--port", str(args.port), "--host", "127.0.0.1"],
        cwd=ROOT, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    failures = []

    def check(name, fn):
        try:
            detail = fn()
            print("ok    %-34s %s" % (name, detail or ""))
        except Exception as e:
            failures.append(name)
            print("FAIL  %-34s %r" % (name, e))

    try:
        wait_for_port(args.port, proc)
        alice = Client(args.port, "Alice")
        bob = Client(args.port, "Bob")
        carol = Client(args.port, "Carol")

        def logins():
            assert alice.login.get("mReturnCode") == 0
            assert alice.name() == "Alice" and bob.name() == "Bob"
            assert alice.player_id() != bob.player_id()
            return "ids %s / %s" % (alice.player_id(), bob.player_id())

        def sites():
            # each player picks a turf site during the intro flow
            a = alice.post("game/api/v1/turf/location/2")["mDataBags"]
            b = bob.post("game/api/v1/turf/location/4")["mDataBags"]
            assert a["TurfBag"]["Turf"]["LocationName"], a
            assert b["TurfBag"]["Turf"]["LocationName"], b
            assert a["TurfBag"]["Turf"]["LocationName"] != b["TurfBag"]["Turf"]["LocationName"]
            return "alice->%s bob->%s" % (a["TurfBag"]["Turf"]["LocationName"],
                                          b["TurfBag"]["Turf"]["LocationName"])

        def mutual_roster():
            ao = alice.opponents()
            bo = bob.opponents()
            a_ids = [o["mPlayerDataID"] for o in ao["mOpponents"]]
            b_ids = [o["mPlayerDataID"] for o in bo["mOpponents"]]
            assert bob.player_id() in a_ids, "alice does not see bob on the map"
            assert alice.player_id() in b_ids, "bob does not see alice on the map"
            ai_count = sum(1 for i, o in enumerate(ao["mOpponents"])
                           if o["mPlayerDataID"].startswith("20"))
            assert ai_count >= 5, "too few AI rivals left: %d" % ai_count
            return "each sees the other; %d AI rivals remain for alice" % ai_count

        site_taken = {}

        def raid_setup():
            ao = alice.opponents()
            for i, o in enumerate(ao["mOpponents"]):
                if o["mPlayerDataID"] == bob.player_id():
                    site_taken["idx"] = i
            assert "idx" in site_taken, "bob not on alice's map"
            return "bob holds site index %d for alice" % site_taken["idx"]

        def raid_run():
            idx = site_taken["idx"]
            alice.post("game/api/v1/raid/startraid/%d" % idx)
            before_bob = bob.dirty()
            reply = alice.post("game/api/v1/raid/endraid/%d/1/0" % idx)
            assert reply["mReturnCode"] == 0, reply
            take = int(reply["mDirtyMoneyGained"]) + int(reply["mDirtyMoneyGainedFromSafes"])
            assert take > 0, "no dirty money taken: %r" % reply
            after_bob = bob.dirty()
            lost = before_bob - after_bob
            expected = min(before_bob, take // 4)
            assert lost == expected, "bob lost %d, expected %d" % (lost, expected)
            # the whole world now sees that site on cooldown
            cooldown = bob.opponents()["mOpponents"][idx]["mRemainingSeconds"]
            carol_seen = carol.opponents()["mOpponents"][idx]["mRemainingSeconds"]
            assert cooldown > 0 and carol_seen > 0, (cooldown, carol_seen)
            return "take %d, bob lost %d, site cooling down for everyone (%ds)" % (
                take, lost, cooldown)

        def raid_notice():
            msgs = bob.get("social/api/v1/messaging")
            assert msgs.get("mReturnCode") == 0
            texts = [m.get("mBody", "") for m in msgs.get("mMessages", [])]
            assert any("raid" in t.lower() for t in texts), texts
            return "defender was told: %r" % texts[-1][:60]

        def friendship():
            reply = alice.post("game/api/v1/playerdata/addfriendbyplayername",
                               {"name": "Bob"})
            assert reply["mReturnCode"] == 0, reply
            af = alice.get("accounts/api/v1/friends")["mFriendInfos"]
            bf = bob.get("accounts/api/v1/friends")["mFriendInfos"]
            assert len(af) == 1 and af[0]["mFriendAccountName"] == "Bob", af
            assert len(bf) == 1 and bf[0]["mFriendAccountName"] == "Alice", bf
            assert af[0]["mPresence"] in (0, 1)
            return "mutual friends: %s <-> %s" % (af[0]["mFriendAccountName"],
                                                  bf[0]["mFriendAccountName"])

        def profiles():
            p = alice.get("game/api/v1/profile/playerdata/%s" % bob.player_id())
            assert p["mReturnCode"] == 0, p
            assert p["mPlayerName"] == "Bob" and p["mIsAI"] is False, p
            me = alice.get("game/api/v1/profile/playerdata/%s" % alice.player_id())
            assert me["mPlayerName"] == "Alice" and me["mIsAI"] is False, me
            assert me["mRaidSuccesses"] == 1, me     # the raid above counts for alice
            return "alice profile live: raids %d/%d" % (me["mRaidSuccesses"],
                                                        me["mRaidAttempts"])

        def leaderboard():
            boards = carol.get("social/api/v1/leaderboards")["mLeaderboards"]
            face = [b for b in boards if b["mID"] == 1][0]
            rows = face["mResultSets"][0]["mResults"]
            names = [r["mUserName"] for r in rows]
            assert "Alice" in names and "Bob" in names and "Carol" in names, names
            assert all(rows[i]["mRank"] == i + 1 for i in range(len(rows)))
            return "%d accounts ranked: %s" % (len(rows), ", ".join(names))

        def messaging():
            bob_account = bob.bags()["PlayerDataBag"]["AccountID"]
            alice_account = alice.bags()["PlayerDataBag"]["AccountID"]
            alice.post("messaging/api/v1/private/%s" % bob_account,
                       {"mToAccountID": bob_account, "mFromAccountID": alice_account,
                        "mMessageText": "meet at the warehouse"})
            conv = bob.get("messaging/api/v1/private/%s" % alice_account)
            bodies = [m.get("mBody", "") for m in conv.get("mMessages", [])]
            assert "meet at the warehouse" in bodies, bodies
            return "private message delivered: %r" % bodies[-1]

        def triads():
            made = alice.post("game/api/v1/triads/triad", {"name": "Warehouse Four", "tag": "WH4"})
            assert made["mReturnCode"] == 0, made
            triad_id = made["mTriad"]["TriadID"]
            joined = bob.post("game/api/v1/triads/triad/%s/" % triad_id)
            assert joined["mReturnCode"] == 0, joined
            members = alice.get("game/api/v1/triads/triadmembers/%s/" % triad_id)
            names = [m["Name"] for m in members["mTriadMembers"]]
            assert "Alice" in names and "Bob" in names, names
            mine = carol.get("game/api/v1/triads/playertriad")
            assert mine.get("mTriad") in (None, {}), mine
            return "triad %s: %s" % (triad_id, ", ".join(names))

        def invite_flow():
            bob_account = bob.bags()["PlayerDataBag"]["AccountID"]
            alice.post("game/api/v1/triads/triadinvitation/%s/" % bob_account)
            invites = carol.get("game/api/v1/triads/triadinvitation")  # carol has none
            assert invites["mTriadInvites"] == [], invites
            bob_invites = bob.get("game/api/v1/triads/triadinvitation")
            rows = bob_invites["mTriadInvites"]
            assert rows, "bob got no invite"
            accept = bob.post("game/api/v1/triads/triadinvitation/%s/1" % rows[0]["TriadInvitationID"])
            assert accept["mReturnCode"] == 0, accept
            members = bob.get("game/api/v1/triads/triadmembers/")
            return "invite accepted, %d members" % len(members["mTriadMembers"])

        def isolation():
            # an anonymous request (no cookie) still gets the plain single-player server
            ctx = ssl.create_default_context()
            ctx.check_hostname = False
            ctx.verify_mode = ssl.CERT_NONE
            url = "https://127.0.0.1:%d/game/api/v1/playerdata/serializedplayerdata/8191" % args.port
            with urllib.request.urlopen(url, context=ctx, timeout=10) as r:
                bags = json.loads(r.read())
            pdb = bags["PlayerDataBag"]
            assert pdb["PlayerDataID"] == "1001" and pdb["Name"] == "Player", pdb
            return "anonymous clients keep the original single-player profile"

        check("logins", logins)
        check("turf sites", sites)
        check("mutual world map", mutual_roster)
        check("raid setup", raid_setup)
        check("raid payout + defender loss", raid_run)
        check("defender notified", raid_notice)
        check("friends", friendship)
        check("live profiles", profiles)
        check("leaderboards", leaderboard)
        check("private messages", messaging)
        check("triads", triads)
        check("triad invite", invite_flow)
        check("session isolation", isolation)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        shutil.rmtree(data_dir, ignore_errors=True)

    if failures:
        print("\n%d check(s) failed: %s" % (len(failures), ", ".join(failures)))
        return 1
    print("\nall checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())