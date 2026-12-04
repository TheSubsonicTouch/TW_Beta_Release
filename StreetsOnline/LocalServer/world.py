"""World layer for StreetsOnline: many players on one server.

The single-player LocalServer keeps one profile in state.json. This module adds a
world on top of it:

* one account profile per login name (each a regular State file under accounts/),
* login sessions (the client's connect.sid cookie maps to an account),
* a rival roster built from the real players who own the seven turf sites
  (empty sites keep the generated AI rivals, so a lone server still plays
  exactly like the original),
* a global per-site raid cooldown, so everyone sees the same world map,
* friends, triads (player clans), private messages and server notices,
* leaderboards across all accounts.

Single-player behaviour is preserved: every world function is a no-op for a
State that is not one of this world's accounts (tests swap in throwaway
profiles that way), and a server with one account produces the same roster the
original server did.

Environment:
    TW_DATA_DIR   where accounts/ and world.json live (default: next to this file)
"""
import copy
import json
import os
import random
import shutil
import threading
import time

import state
from state import State, TURF_LOCATIONS, AI_NAMES, RIVAL_RAID_COOLDOWN

HERE = os.path.dirname(os.path.abspath(__file__))
DATA_DIR = os.environ.get("TW_DATA_DIR") or HERE

SITE_COUNT = 7
ONLINE_WINDOW = 120          # seconds since last heartbeat that still counts as online
DEFENDER_LOOT_SHARE = 0.25   # fraction of the attacker's raid take the defender loses
MESSAGE_LIMIT = 50           # inbox size per account
NOTICE_LIMIT = 100
SESSION_LIMIT = 256
ID_BASE = 300001             # real players get ids away from the built-in 1001/2001+


def _now():
    return int(time.time())


def _mtime(path):
    try:
        return os.path.getmtime(path)
    except OSError:
        return None


class World:
    def __init__(self, data_dir=DATA_DIR):
        self.data_dir = data_dir
        self.accounts_dir = os.path.join(data_dir, "accounts")
        os.makedirs(self.accounts_dir, exist_ok=True)
        self.lock = threading.RLock()      # shared by every account State
        self.local = threading.local()     # per-request current account
        self.accounts = {}                 # key -> State
        self._ai_cache = {}                # site -> generated AI rival player
        self.ws = {}                       # key -> [connections] for live pushes
        self.world = self._load()
        self._world_mtime = _mtime(os.path.join(self.data_dir, "world.json"))

    # -- persistence ---------------------------------------------------------
    def _load(self):
        path = os.path.join(self.data_dir, "world.json")
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                data = json.load(f)
        else:
            data = {}
        data.setdefault("version", 1)
        data.setdefault("next_id", ID_BASE)
        data.setdefault("next_clan", 1)
        data.setdefault("next_notice", 1)
        data.setdefault("sessions", {})
        data.setdefault("site_cooldowns", {})
        data.setdefault("clans", {})
        data.setdefault("clan_invites", [])
        data.setdefault("notices", [])
        data.setdefault("messages", {})
        return data

    def save(self):
        with self.lock:
            path = os.path.join(self.data_dir, "world.json")
            tmp = path + ".tmp"
            with open(tmp, "w", encoding="utf-8") as f:
                json.dump(self.world, f, indent=1)
            os.replace(tmp, path)
            self._world_mtime = _mtime(path)

    def reload_if_changed(self):
        """Pick up world.json edits made outside the server (e.g. post_notice.py)."""
        path = os.path.join(self.data_dir, "world.json")
        m = _mtime(path)
        with self.lock:
            if m is None or m == getattr(self, "_world_mtime", None):
                return False
            self._world_mtime = m
            self.world = self._load()
            return True

    def _migrate_legacy(self, key):
        """First guest login on an upgraded install: adopt the old state.json."""
        guest_path = self._account_path(key)
        legacy = os.path.join(HERE, "state.json")
        if key == "guest" and not os.path.exists(guest_path) and os.path.exists(legacy):
            try:
                shutil.copy2(legacy, guest_path)
            except OSError:
                pass

    def _account_path(self, key):
        safe = "".join(c for c in key if c.isalnum() or c in "-_.")[:48] or "guest"
        return os.path.join(self.accounts_dir, safe + ".json")

    # -- accounts --------------------------------------------------------------
    def normalize(self, username):
        key = (username or "").strip().lower()
        key = "".join(c for c in key if c.isalnum() or c in "-_ ")[:24].strip()
        return key or "guest"

    def state_for(self, key):
        key = self.normalize(key)
        with self.lock:
            st = self.accounts.get(key)
            if st is not None:
                return st
            self._migrate_legacy(key)
            path = self._account_path(key)
            fresh = not os.path.exists(path)
            st = State(path)
            st.lock = self.lock              # one world lock: no cross-account deadlocks
            st.mp_key = key
            if fresh:
                self._create_identity(st, key)
            st.data.setdefault("meta", {}).setdefault("account", key)
            self.accounts[key] = st
            self.save()
            return st

    def _create_identity(self, st, key):
        """Give a brand-new account its own ids and display name."""
        with self.lock:
            pid = self.world["next_id"]
            self.world["next_id"] += 2
        pdb = st.data["player"]["PlayerDataBag"]
        pdb["PlayerDataID"] = str(pid)
        pdb["AccountID"] = str(pid + 1)
        if pdb.get("Name") in (None, "", "Player"):
            pdb["Name"] = key[:32]
        st.data.setdefault("raid_stats", {"attempts": 0, "successes": 0,
                                          "received": 0, "lost_dirty": 0})
        st.data.setdefault("friends", [])
        st.data.setdefault("friend_requests", [])
        st.save()

    def key_of(self, st):
        return getattr(st, "mp_key", None)

    def find_by_id(self, player_id):
        """Locate any account by PlayerDataID or AccountID (live player dict)."""
        want = str(player_id)
        with self.lock:
            for st in self.accounts.values():
                pdb = st.data["player"]["PlayerDataBag"]
                if want in (pdb.get("PlayerDataID"), pdb.get("AccountID")):
                    return st.data["player"]
        return None

    def find_by_name(self, name):
        """Locate an account by account key or in-game display name."""
        want = (name or "").strip().lower()
        if not want:
            return None
        with self.lock:
            for key, st in self.accounts.items():
                pdb = st.data["player"]["PlayerDataBag"]
                if key == want or pdb.get("Name", "").lower() == want:
                    return key
        return None

    # -- sessions ---------------------------------------------------------------
    def login(self, username):
        key = self.normalize(username)
        st = self.state_for(key)
        # Keep the player's chosen casing as the display name (the account key
        # stays lower-case); only fresh accounts get the default applied.
        raw = (username or "").strip()[:32]
        pdb = st.data["player"]["PlayerDataBag"]
        if raw and pdb.get("Name") == key:
            pdb["Name"] = raw
        token = "%032x" % random.getrandbits(128)
        with self.lock:
            sessions = self.world["sessions"]
            sessions[token] = {"account": key, "at": _now()}
            if len(sessions) > SESSION_LIMIT:      # prune the oldest
                for old in sorted(sessions, key=lambda t: sessions[t]["at"])[:len(sessions) - SESSION_LIMIT]:
                    sessions.pop(old, None)
            st.data.setdefault("meta", {})["last_seen"] = _now()
            self.save()
            st.save()
        return token

    def account_for_token(self, token):
        if not token:
            return None
        entry = self.world.get("sessions", {}).get(token)
        return entry["account"] if entry else None

    def touch(self, key):
        if not key:
            return
        st = self.accounts.get(key)
        if st is not None:
            st.data.setdefault("meta", {})["last_seen"] = _now()

    def is_online(self, key):
        st = self.accounts.get(key)
        if st is None:
            return False
        return _now() - int(st.data.get("meta", {}).get("last_seen", 0)) <= ONLINE_WINDOW

    # -- per-request current account --------------------------------------------
    def set_current(self, key):
        self.local.account = key

    def current(self):
        return self.state_for(getattr(self.local, "account", None) or "guest")

    # -- turf sites ---------------------------------------------------------------
    def site_of(self, st):
        loc = (st.data["player"].get("TurfBag", {}).get("Turf", {}) or {}).get("LocationName")
        try:
            return TURF_LOCATIONS.index(loc) + 1
        except ValueError:
            return None

    def owner_of_site(self, site, exclude=None):
        with self.lock:
            for key, st in self.accounts.items():
                if key != exclude and self.site_of(st) == site:
                    return key
        return None

    def set_site(self, st, site):
        """Assign the account a turf site, keeping sites exclusive between players.

        Returns the site actually assigned (the request is honoured when the site
        is free or already theirs; otherwise the first free site is used).
        """
        key = self.key_of(st)
        if key is None:
            return site
        site = max(1, min(SITE_COUNT, int(site)))
        with self.lock:
            if self.site_of(st) == site or self.owner_of_site(site, exclude=key) is None:
                st.data["player"]["TurfBag"]["Turf"]["LocationName"] = TURF_LOCATIONS[site - 1]
                st.save()
                return site
            for candidate in range(1, SITE_COUNT + 1):
                if self.owner_of_site(candidate, exclude=key) is None:
                    st.data["player"]["TurfBag"]["Turf"]["LocationName"] = TURF_LOCATIONS[candidate - 1]
                    st.save()
                    return candidate
        return site

    # -- rival roster ---------------------------------------------------------------
    def _ai_rival(self, site):
        rival = self._ai_cache.get(site)
        if rival is None:
            rival = state.new_player(2001 + site, AI_NAMES[site - 1], site - 1,
                                     TURF_LOCATIONS[site - 1], site - 1)
            self._ai_cache[site] = rival
        return rival

    def sync_roster(self, st):
        """Rebuild st's opponent list: real players own the sites they hold.

        A State that is not a world account (tests, or a plain single-player
        server) keeps whatever opponents it already has - the no-op preserves
        the original single-player behaviour exactly.
        """
        key = self.key_of(st)
        if key is None:
            return False
        with self.lock:
            owners = {}
            for other, other_st in self.accounts.items():
                if other == key:
                    continue
                site = self.site_of(other_st)
                if site and site not in owners:
                    owners[site] = other
            cooldowns = self.world["site_cooldowns"]
            opponents = []
            for site in range(1, SITE_COUNT + 1):
                wait = int(float(cooldowns.get(str(site), 0)))
                if site in owners:
                    data = copy.deepcopy(self.accounts[owners[site]].data["player"])
                    opponents.append({"type": 0, "cooldown_until": wait,
                                      "data": data, "real": owners[site]})
                else:
                    opponents.append({"type": 0, "cooldown_until": wait,
                                      "data": copy.deepcopy(self._ai_rival(site))})
            st.data["opponents"] = opponents
        return True

    def sync_all(self):
        for st in list(self.accounts.values()):
            self.sync_roster(st)

    def site_cooldown(self, site):
        return int(float(self.world["site_cooldowns"].get(str(site), 0)))

    def set_site_cooldown(self, site, seconds=RIVAL_RAID_COOLDOWN):
        with self.lock:
            self.world["site_cooldowns"][str(site)] = int(time.time() + seconds)
            self.save()

    # -- raids between players -------------------------------------------------------
    def raid_started(self, attacker_st, index):
        """Tell the defender (when real) that someone is coming."""
        key = self.key_of(attacker_st)
        if key is None or not 0 <= index < SITE_COUNT:
            return None
        rec = attacker_st.data["opponents"][index]
        defender = rec.get("real")
        if not defender or defender not in self.accounts:
            return None
        attacker_name = attacker_st.data["player"]["PlayerDataBag"].get("Name", key)
        dst = self.accounts[defender]
        dst.data.setdefault("raid_stats", {"attempts": 0, "successes": 0,
                                           "received": 0, "lost_dirty": 0})
        dst.data["raid_stats"]["received"] += 1
        dst.save()
        self.send_message(key, defender,
                          "[StreetsOnline] %s started raiding your turf at site %d."
                          % (attacker_name, index + 1))
        return defender

    def raid_finished(self, attacker_st, index, success, dirty_total, face_total=0):
        """Apply the world-side consequences of a raid on a real player's site.

        The attacker's own payouts are the original server's business (handlers
        already pay them); here the defender loses a share of the take, everyone
        sees the site go on its post-raid cooldown, and the defender is told.
        """
        key = self.key_of(attacker_st)
        if key is None or not 0 <= index < SITE_COUNT:
            return None
        rec = attacker_st.data["opponents"][index]
        defender = rec.get("real")
        attacker_name = attacker_st.data["player"]["PlayerDataBag"].get("Name", key)
        stats = attacker_st.data.setdefault("raid_stats", {"attempts": 0, "successes": 0,
                                                           "received": 0, "lost_dirty": 0})
        stats["attempts"] += 1
        if success:
            stats["successes"] += 1
            self.set_site_cooldown(index + 1)
        attacker_st.save()
        if not defender or defender not in self.accounts:
            return None
        dst = self.accounts[defender]
        dstats = dst.data.setdefault("raid_stats", {"attempts": 0, "successes": 0,
                                                    "received": 0, "lost_dirty": 0})
        lost = 0
        if success:
            bag = dst.data["player"].setdefault("CurrencyBag", {})
            held = max(0, int(float(bag.get("DirtyMoney", 0) or 0)))
            lost = min(held, int(max(0, dirty_total) * DEFENDER_LOOT_SHARE))
            bag["DirtyMoney"] = str(held - lost)
            dstats["lost_dirty"] += lost
        dst.save()
        if success and lost:
            text = ("[StreetsOnline] %s raided your turf at site %d and made off with "
                    "%d dirty money." % (attacker_name, index + 1, lost))
        elif success:
            text = ("[StreetsOnline] %s raided your turf at site %d." % (attacker_name, index + 1))
        else:
            text = "[StreetsOnline] %s failed to take your turf at site %d." % (attacker_name, index + 1)
        self.send_message(key, defender, text)
        return {"defender": defender, "lost_dirty": lost}

    # -- friends ------------------------------------------------------------------------
    def friends_of(self, key):
        st = self.accounts.get(key)
        return list(st.data.get("friends", [])) if st else []

    def add_friend_by_name(self, key, name):
        """Instant mutual friendship (v1): both lists gain each other."""
        target = self.find_by_name(name)
        if not target or target == key:
            return None, "No enforcer by that name."
        with self.lock:
            for me, them in ((key, target), (target, key)):
                st = self.accounts.get(me)
                if st is None:
                    continue
                friends = st.data.setdefault("friends", [])
                if them not in friends:
                    friends.append(them)
                requests = st.data.setdefault("friend_requests", [])
                if me in requests:
                    requests.remove(me)
                st.save()
        return target, "You are now friends with %s." % self.accounts[target].data["player"]["PlayerDataBag"].get("Name", target)

    def remove_friend(self, key, who):
        target = self.find_by_name(who) or (who if who in self.accounts else None)
        if not target or target == key:
            return False
        with self.lock:
            for me, them in ((key, target), (target, key)):
                st = self.accounts.get(me)
                if st is not None and them in st.data.get("friends", []):
                    st.data["friends"].remove(them)
                    st.save()
        return True

    def friend_rows(self, key):
        """Display rows for the friend list response (superset of likely fields)."""
        rows = []
        for other in self.friends_of(key):
            st = self.accounts.get(other)
            if st is None:
                continue
            pdb = st.data["player"]["PlayerDataBag"]
            xp = int(pdb.get("EnforcerXP", 0) or 0)
            level = max(1, sum(1 for need in state.XP_LEVELS if xp >= need))
            rows.append({
                "mAccountID": str(pdb.get("AccountID", "0")),
                "mPlayerDataID": str(pdb.get("PlayerDataID", "0")),
                "mPlayerName": pdb.get("Name", other),
                "mName": pdb.get("Name", other),
                "mUserName": other,
                "mFace": str(pdb.get("Face", "0")),
                "mXP": xp,
                "mXPLevel": level,
                "mIsOnline": self.is_online(other),
                "mLastSeen": int(st.data.get("meta", {}).get("last_seen", 0)),
                "mAvatarURL": pdb.get("AvatarUrl", ""),
            })
        return rows

    # -- triads (player clans) ----------------------------------------------------------
    def _clan(self, clan_id):
        return self.world["clans"].get(str(clan_id))

    def clan_of(self, key):
        with self.lock:
            for cid, clan in self.world["clans"].items():
                if key in clan["members"]:
                    return cid, clan
        return None, None

    def create_clan(self, key, name, tag=""):
        name = (name or "").strip()[:32]
        if not name:
            return None, "A triad needs a name."
        with self.lock:
            for clan in self.world["clans"].values():
                if clan["name"].lower() == name.lower():
                    return None, "That name is taken."
            cid = str(self.world["next_clan"])
            self.world["next_clan"] += 1
            self.world["clans"][cid] = {
                "id": cid, "name": name, "tag": (tag or "").strip()[:8].upper(),
                "leader": key, "members": [key], "created": _now(),
            }
            self.save()
        return cid, self.world["clans"][cid]

    def join_clan(self, key, clan_id):
        clan = self._clan(clan_id)
        if clan is None:
            return False, "No such triad."
        if key in clan["members"]:
            return True, "Already a member."
        with self.lock:
            for other_id, other in self.world["clans"].items():
                if key in other["members"] and other_id != str(clan_id):
                    other["members"].remove(key)
            clan["members"].append(key)
            self.save()
        return True, "Joined %s." % clan["name"]

    def leave_clan(self, key, clan_id):
        clan = self._clan(clan_id)
        if clan is None or key not in clan["members"]:
            return False
        with self.lock:
            clan["members"].remove(key)
            if clan["leader"] == key and clan["members"]:
                clan["leader"] = clan["members"][0]
            self.save()
        return True

    def clan_rows(self, clan, exclude_member=False, key=None):
        leader = self.accounts.get(clan["leader"])
        leader_name = leader.data["player"]["PlayerDataBag"].get("Name", clan["leader"]) if leader else clan["leader"]
        return {
            "TriadID": clan["id"], "mTriadID": clan["id"],
            "Name": clan["name"], "mName": clan["name"],
            "Tag": clan.get("tag", ""), "mTag": clan.get("tag", ""),
            "Leader": leader_name, "mLeader": leader_name,
            "LeaderAccountID": str(leader.data["player"]["PlayerDataBag"].get("AccountID", "0")) if leader else "0",
            "MemberCount": len(clan["members"]), "mMemberCount": len(clan["members"]),
            "Open": True, "mIsMember": bool(key and key in clan["members"]),
        }

    def joinable_clans(self, key):
        with self.lock:
            return [self.clan_rows(c, key=key) for c in self.world["clans"].values()
                    if key not in c["members"]]

    def search_clans(self, query, key=None):
        q = (query or "").strip().lower()
        with self.lock:
            return [self.clan_rows(c, key=key) for c in self.world["clans"].values()
                    if not q or q in c["name"].lower() or q in c.get("tag", "").lower()]

    def member_rows(self, clan_id):
        clan = self._clan(clan_id)
        if clan is None:
            return []
        rows = []
        for member in clan["members"]:
            st = self.accounts.get(member)
            if st is None:
                continue
            pdb = st.data["player"]["PlayerDataBag"]
            rows.append({
                "Name": pdb.get("Name", member), "mName": pdb.get("Name", member),
                "TriadID": clan["id"], "PlayerDataID": str(pdb.get("PlayerDataID", "0")),
                "AccountID": str(pdb.get("AccountID", "0")),
                "Face": str(pdb.get("Face", "0")), "mFace": str(pdb.get("Face", "0")),
                "mIsLeader": member == clan["leader"],
            })
        return rows

    def invite_to_clan(self, key, clan_id, target):
        clan = self._clan(clan_id)
        target_key = (self.key_by_account_id(target) or self.find_by_name(target) or target)
        if clan is None or key not in clan["members"] or target_key not in self.accounts:
            return None
        invite = {"id": str(len(self.world["clan_invites"]) + 1),
                  "TriadID": clan["id"], "InvitedPlayer": target_key,
                  "RequestingPlayer": key, "at": _now()}
        self.world["clan_invites"].append(invite)
        self.world["clan_invites"] = self.world["clan_invites"][-50:]
        self.save()
        return invite

    def invites_for(self, key):
        return [i for i in self.world["clan_invites"] if i["InvitedPlayer"] == key]

    def respond_invite(self, key, invite_id, accept):
        for i, invite in enumerate(self.world["clan_invites"]):
            if invite["id"] == str(invite_id) and invite["InvitedPlayer"] == key:
                self.world["clan_invites"].pop(i)
                self.save()
                if accept:
                    return self.join_clan(key, invite["TriadID"])
                return True, "Invite declined."
        return False, "No such invitation."

    # -- private messaging ---------------------------------------------------------------
    def send_message(self, sender, recipient, text):
        text = (text or "")[:512]
        if not recipient or recipient not in self.accounts or not text:
            return None
        src = self.accounts.get(sender)
        src_name = src.data["player"]["PlayerDataBag"].get("Name", sender) if src else sender
        msg = {"id": "%d-%06x" % (_now(), random.getrandbits(20)),
               "from": sender, "from_name": src_name, "text": text, "at": _now(), "read": False}
        with self.lock:
            inbox = self.world["messages"].setdefault(recipient, [])
            inbox.append(msg)
            del inbox[:-MESSAGE_LIMIT]
            self.save()
        self.push_ws(recipient, {"mMessageType": "private", "mMessage": msg})
        return msg

    def inbox(self, key, mark_read=True):
        with self.lock:
            messages = self.world["messages"].get(key, [])
            if mark_read:
                for m in messages:
                    m["read"] = True
                self.save()
            return list(messages)

    def inbox_rows(self, key):
        rows = []
        for m in self.inbox(key):
            sender = self.accounts.get(m["from"])
            if sender is not None:
                sender_id = str(sender.data["player"]["PlayerDataBag"].get("AccountID", "0"))
            else:
                sender_id = "0"
            rows.append({
                "mMessageID": m["id"], "mID": m["id"],
                "mSenderAccountID": sender_id, "mSenderKey": m["from"],
                "mSenderName": m["from_name"], "mName": m["from_name"],
                "mBody": m["text"], "mText": m["text"], "mMessage": m["text"],
                "mSentDateTime": time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(m["at"])),
                "mRead": bool(m["read"]),
            })
        return rows

    def conversation_rows(self, key, other):
        """Inbox rows exchanged with one account (sender side of the inbox)."""
        if other is None:
            return self.inbox_rows(key)
        return [r for r in self.inbox_rows(key) if r["mSenderKey"] == other]

    def key_by_account_id(self, account_id):
        want = str(account_id or "")
        for other, st in self.accounts.items():
            if st.data["player"]["PlayerDataBag"].get("AccountID") == want:
                return other
        return None

    # -- websocket connections (live delivery) -------------------------------------------
    def register_ws(self, key, conn):
        if not key:
            return
        self.ws.setdefault(key, []).append(conn)

    def unregister_ws(self, key, conn):
        conns = self.ws.get(key)
        if conns and conn in conns:
            conns.remove(conn)

    def push_ws(self, key, frame):
        for conn in list(self.ws.get(key, [])):
            try:
                conn.send_json(frame)
            except Exception:
                self.unregister_ws(key, conn)

    # -- notices -----------------------------------------------------------------------------
    def add_notice(self, name, content, priority=1, hours=24):
        with self.lock:
            nid = self.world["next_notice"]
            self.world["next_notice"] += 1
            now = _now()
            self.world["notices"].append({
                "mNoticeID": nid, "mNoticeName": name, "mNoticeContent": content,
                "mNoticeDestination": "all", "mPriority": priority, "mLanguage": "English",
                "mImageLocation": "",
                "mActiveDateTime": time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(now)),
                "mExpireDateTime": time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(now + hours * 3600)),
                "until": now + hours * 3600,
            })
            self.world["notices"] = self.world["notices"][-NOTICE_LIMIT:]
            self.save()
        return nid

    def notices(self):
        now = _now()
        return [{k: v for k, v in n.items() if k != "until"}
                for n in self.world["notices"] if int(n.get("until", 0)) >= now]

    # -- leaderboards --------------------------------------------------------------------------
    def rankings(self, board_id):
        """All accounts as leaderboard rows, best first."""
        rows = []
        with self.lock:
            for key, st in self.accounts.items():
                pdb = st.data["player"]["PlayerDataBag"]
                stats = st.data.get("raid_stats", {})
                if board_id == 2:
                    value = int(stats.get("successes", 0))
                elif board_id == 3:
                    value = int(pdb.get("EnforcerXP", 0) or 0)
                else:
                    value = int(float(pdb.get("Face", 0) or 0))
                rows.append({
                    "mAccountID": str(pdb.get("AccountID", "0")),
                    "mUserName": pdb.get("Name", key),
                    "mAvatarURL": pdb.get("AvatarUrl", ""),
                    "mRank": 0, "mValue": str(value), "mFormattedValue": str(value),
                    "_value": value,
                })
        rows.sort(key=lambda r: (-r["_value"], r["mUserName"].lower()))
        for i, row in enumerate(rows):
            row["mRank"] = i + 1
            row.pop("_value", None)
        return rows


WORLD = World()