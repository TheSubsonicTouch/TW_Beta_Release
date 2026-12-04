"""Endpoint handlers for the local Triad Wars server.

Each handler is registered with @route(service, "path/prefix") and receives
(req, method, parts, body, query); `parts` is the method path split on "/"
after "/<service>/api/v1/". Return a JSON-serialisable object, or
(status, object).

StreetsOnline: when a request carries a session cookie issued by server.py
(the client's login), the module-level STATE points at that account's profile
for the duration of the request and STATE.opponents() answers from the shared
world (world.py). Requests without a session keep the original single-player
State() exactly as before, so the offline tests and the plain local server are
unaffected.
"""
import json
import random
import time

import schema
import state
from state import State
import world

ROUTES = {}


class _StateProxy:
    """Module-level STATE slot: the logged-in account's profile, or the fallback.

    server.py resolves the session cookie and calls enter_account() on the
    request's thread before dispatching; without a session the proxy hands out
    the original single-player State() (so tests and the plain local server see
    exactly the old behaviour).
    """

    def __init__(self):
        self.fallback = State()

    @property
    def _target(self):
        account = getattr(world.WORLD.local, "account", None)
        return world.WORLD.state_for(account) if account else self.fallback

    @property
    def data(self):
        return self._target.data

    @property
    def lock(self):
        return self._target.lock

    def save(self):
        return self._target.save()

    def player_bags(self, mask):
        return self._target.player_bags(mask)

    def bags(self, player, mask):
        return State.bags(player, mask)

    def opponents(self, mask=0x1FFF):
        target = self._target
        if world.WORLD.key_of(target):
            world.WORLD.sync_roster(target)
        return target.opponents(mask)

    def __getattr__(self, name):
        return getattr(self._target, name)


def enter_account(req):
    """Point this thread's STATE at the request's account (if it logged in)."""
    account = session_account(req)
    world.WORLD.set_current(account)
    if account:
        st = world.WORLD.state_for(account)
        world.WORLD.sync_roster(st)
        world.WORLD.touch(account)
    return account


def _current_state():
    """The State the current request works on, even if STATE was swapped (tests)."""
    return STATE._target if hasattr(STATE, "_target") else STATE


STATE = _StateProxy()


def session_token(req):
    """The raw connect.sid cookie of a request ('' when absent)."""
    try:
        raw = req.headers.get("Cookie")
    except (AttributeError, LookupError):
        raw = None
    for part in (raw or "").split(";"):
        if "=" in part:
            name, _, value = part.strip().partition("=")
            if name == "connect.sid":
                return value
    return ""


def session_account(req):
    """The account a request's session cookie belongs to (None = single player)."""
    token = session_token(req)
    return world.WORLD.account_for_token(token) if token else None


def route(service, prefix):
    def deco(fn):
        ROUTES[(service, prefix)] = fn
        return fn
    return deco


def dispatch(service, parts):
    for n in range(len(parts), -1, -1):
        fn = ROUTES.get((service, "/".join(parts[:n])))
        if fn:
            return fn
    return None


def ok(**extra):
    """Standard success wrapper: callbacks read mReturnCode (0 = success) and mMessage."""
    out = {"mReturnCode": 0, "mMessage": ""}
    out.update(extra)
    return out


def _int(s, default=0):
    try:
        return int(s)
    except (TypeError, ValueError):
        return default


def _json(body):
    try:
        return json.loads(body.decode("utf-8")) if body else {}
    except ValueError:
        return {}


# ---- logging service: telemetry is accepted and dropped ----------------------
@route("logging", "metrics/schema")
def metrics_schema(req, method, parts, body, query):
    return {"ClientSendInterval": 3600, "IncludeMetaData": False, "Schemas": []}


@route("logging", "")
def logging_sink(req, method, parts, body, query):
    return {}


# ---- game service: player data ----------------------------------------------
@route("game", "playerdata/serializedplayerdata")
def serialized_player_data(req, method, parts, body, query):
    # playerdata/serializedplayerdata/<bagmask>[/opponent/<index>]
    # Unlike the action endpoints, which nest the bags under "mDataBags", this reply IS the
    # bag object: the client passes the response root straight to its bag parser. Wrapping it
    # leaves the local player record blank (no name, no turf), which later strands the
    # first-raid results screen.
    mask = _int(parts[2] if len(parts) > 2 else None, 0x1FFF)
    if len(parts) >= 5 and parts[3] == "opponent":
        idx = _int(parts[4])
        opps = STATE.data["opponents"]
        if 0 <= idx < len(opps):
            return State.bags(opps[idx]["data"], mask)
        return {"mRequestedBags": 0}
    with STATE.lock:
        _refresh_laundry()
        _settle_turf()
    return STATE.player_bags(mask)


@route("game", "playerdata/opponents")
def opponents(req, method, parts, body, query):
    infos, bags = STATE.opponents()
    return {"mOpponents": infos, "mOpponentDataBags": bags}


@route("game", "playerdata/gameplaystate")
def gameplay_state(req, method, parts, body, query):
    if method in ("POST", "PUT"):
        data = _json(body)
        value = data.get("gameplaystate", data.get("mGameplayState", body.decode("utf-8", "replace")))
        with STATE.lock:
            STATE.data["gameplaystate"] = value
            STATE.data["player"]["PlayerDataBag"]["GameplayState"] = value
        STATE.save()
        return {}
    return {"mGameplayState": STATE.data.get("gameplaystate", "")}


@route("game", "playerdata/playersavegame")
def player_save_game(req, method, parts, body, query):
    if method in ("POST", "PUT"):
        data = _json(body)
        with STATE.lock:
            STATE.data["gamestate"] = data.get("gamestate", "")
        STATE.save()
        return {}
    return {"mGameState": STATE.data.get("gamestate", "")}


# Face needed to reach each rank. The client always walks exactly ten entries and then
# indexes the table by the Level it found, so this must be ten tiers, Level 0..9, with
# ascending thresholds; an empty or short table crashes the raid results screen. The
# original thresholds are not in the client, so these values are approximations.
FACE_TIER_THRESHOLDS = [0, 1000, 5000, 15000, 40000, 100000, 250000, 600000, 1500000, 4000000]


@route("game", "playerdata/facetiers")
def face_tiers(req, method, parts, body, query):
    return [{"Value": str(value), "Level": level, "LevelName": "$FACE_LEVEL_%d" % level}
            for level, value in enumerate(FACE_TIER_THRESHOLDS)]


@route("game", "storeaccess")
def store_access(req, method, parts, body, query):
    return {"mHasAccess": True}


# ---- crime scenes: the loot the player's own fights leave in the world ----------
@route("game", "openworldcrimescene")
def open_world_crime_scenes(req, method, parts, body, query):
    """openworldcrimescene/<x>/<y>/<z>/<id> reports a scene; a bare GET lists them.

    The client is the only thing that knows where anything happened, so the server records
    what it reports and hands the same coordinates back. Nothing is placed by the server.
    Each collected scene pays CRIME_SCENE_FACE (state.py).
    """
    if method in ("POST", "PUT") and len(parts) > 4:
        # parts = ["openworldcrimescene", x, y, z, id]
        coords = [_int(parts[i], 0) for i in (1, 2, 3)]
        with STATE.lock:
            scene = state.add_crime_scene(_player(), coords[0], coords[1], coords[2], parts[4])
            STATE.save()
        # The parser declares mReturnCode, mMessage and mDataBags; the two extra members
        # are for the log and the tests (the client ignores what it does not declare).
        return _ok_bags(mCrimeSceneAdded=bool(scene),
                        mCrimeSceneID=scene["OpenWorldCrimeSceneID"] if scene else "0")
    with STATE.lock:
        pruned = state.prune_crime_scenes(_player())
        # An unlocked profile keeps the map littered, around the places the client itself
        # has already fought (state.scatter_crime_scenes). Locked profiles get nothing.
        scattered = state.scatter_crime_scenes(_player())
        scenes = state.crime_scenes(_player())
    if pruned or scattered:
        STATE.save()
    return {"mReturnCode": 0, "mMessage": "", "CrimeScenes": scenes}


@route("game", "openworldcrimescenecollection")
def open_world_crime_scene_collection(req, method, parts, body, query):
    # openworldcrimescenecollection/<scene id>: the player has walked to the scene and
    # taken what was there. The reply's FaceCollected is what the HUD credits.
    scene_id = parts[1] if len(parts) > 1 else "0"
    with STATE.lock:
        scene, face = state.collect_crime_scene(_player(), scene_id)
        bags = _bags(ALL_OWN)
    STATE.save()
    if scene is None:
        return ok(mReturnCode=1, mMessage="That crime scene is no longer there.",
                  CrimeSceneID=str(scene_id), FaceCollected=0, mDataBags=bags)
    return ok(CrimeSceneID=scene["OpenWorldCrimeSceneID"], FaceCollected=face, mDataBags=bags)


@route("game", "raidcrimescene")
def raid_crime_scenes(req, method, parts, body, query):
    # Raid crime scenes are reported only during a raid (raidcrimescene/<room>/<...>); the
    # raid itself is the activity there, so the list stays empty.
    return {"mReturnCode": 0, "mMessage": "", "CrimeScenes": []}


@route("game", "raidcrimescenecompletion")
def raid_crime_scene_completion(req, method, parts, body, query):
    # raidcrimescenecompletion/<scene id>/<racket>: its parser declares mDataBags too.
    return _ok_bags(CrimeSceneID=parts[1] if len(parts) > 1 else "0", FaceCollected=0)


@route("game", "worldencounter/list")
def world_encounters(req, method, parts, body, query):
    return {"WorldEncounters": []}


# ---- game service: triads (StreetsOnline player clans) -------------------------
# The original triads were player clans; the client kept the screens (friends-list
# chat has a "Triad Members" tab, there is a joinable list and a search screen).
# What the client's callbacks actually read (devdata/endpoints.txt):
#   triads/playertriad        -> mTriad (object with TriadID)
#   triads/joinablelist       -> mTriads (array, TriadID read from each)
#   triads/search/<name>      -> mTriads
#   triads/triadmembers/<id>  -> mTriadLeader + mTriadMembers
#                                ({Name, TriadID, PlayerDataID, AccountID, Face})
#   triads/triadinvitation    -> mTriadInvites
#                                ({TriadInvitationID, TriadID, InvitedPlayer, RequestingPlayer})
# The remaining verbs (create/join/leave/invite/accept) are our best reading of
# the endpoint names; every reply carries mReturnCode/mMessage, which is all the
# fire-and-forget callbacks parse.


def _my_key_or_none(req):
    return _mp_req_account(req)


def _clan_payload(clan, key=None):
    """One mTriads/mTriad record (keys the parser reads first)."""
    return world.WORLD.clan_rows(clan, key=key)


@route("game", "triads/triadinvitation")
def triad_invitations(req, method, parts, body, query):
    # triads/triadinvitation          -> my invitations
    # triads/triadinvitation/<id>/    -> (invite request; see the two-arg form)
    # triads/triadinvitation/<a>/<b>  -> answer: a = invitation or triad id, b != 0 accepts
    key = _my_key_or_none(req)
    if key is None:
        return {"mTriadInvites": []}
    if len(parts) == 3:
        # triads/triadinvitation/<account id>[/]: invite that player to my triad.
        # (server.py drops empty path segments, so the trailing-slash form and the
        # bare form both arrive as three parts.)
        _, clan_id, _ = _clan_of(key)
        if clan_id:
            world.WORLD.invite_to_clan(key, clan_id, parts[2])
        return ok()
    if len(parts) >= 4:
        # triads/triadinvitation/<a>/<b>: answer an invitation. The exe passes two
        # u64s; which pair is not confirmed, so both slots are tried against the
        # pending invitations and a non-zero second value means "accept".
        accept = parts[3] not in ("0", "")
        found = None
        for inv in world.WORLD.invites_for(key):
            if parts[2] in (inv["id"], inv["TriadID"]) or parts[3] in (inv["id"], inv["TriadID"]):
                found = inv
                break
        if found:
            _ok_join, message = world.WORLD.respond_invite(key, found["id"], accept)
            return ok(mMessage=message or "")
        return ok(mReturnCode=1, mMessage="No such invitation.")
    invites = world.WORLD.invites_for(key)
    rows = []
    for inv in invites:
        invited_st = world.WORLD.accounts.get(inv["InvitedPlayer"])
        requesting_st = world.WORLD.accounts.get(inv["RequestingPlayer"])
        invited = invited_st.data["player"]["PlayerDataBag"] if invited_st else None
        requesting = requesting_st.data["player"]["PlayerDataBag"] if requesting_st else None
        rows.append({
            "TriadInvitationID": inv["id"], "TriadID": inv["TriadID"],
            "InvitedPlayer": invited["PlayerDataID"] if invited else "0",
            "RequestingPlayer": requesting["PlayerDataID"] if requesting else "0",
            "TriadName": (world.WORLD._clan(inv["TriadID"]) or {}).get("name", ""),
        })
    return {"mReturnCode": 0, "mMessage": "", "mTriadInvites": rows}


def _clan_of(key):
    """(inviter key, clan id, clan) for the logged-in account."""
    _, clan = world.WORLD.clan_of(key)
    return key, (clan["id"] if clan else None), clan


@route("game", "triads/playertriad")
def player_triad(req, method, parts, body, query):
    key = _my_key_or_none(req)
    if key is None:
        return {}
    _, clan = world.WORLD.clan_of(key)
    if clan is None:
        return ok(mTriad=None)
    return ok(mTriad=_clan_payload(clan, key=key))


@route("game", "triads/triadmembers")
def triad_members(req, method, parts, body, query):
    # triads/triadmembers/<triad id>/ (the trailing empty part is normal)
    key = _my_key_or_none(req)
    clan_id = parts[2] if len(parts) > 2 and parts[2] else None
    if clan_id is None and key is not None:
        _, clan = world.WORLD.clan_of(key)
        clan_id = clan["id"] if clan else None
    if clan_id is None:
        return {"mReturnCode": 0, "mMessage": "", "mTriadMembers": []}
    clan = world.WORLD._clan(clan_id)
    if clan is None:
        return {"mReturnCode": 0, "mMessage": "", "mTriadMembers": []}
    members = world.WORLD.member_rows(clan_id)
    leader = None
    for m in members:
        if m.get("mIsLeader"):
            leader = {k: v for k, v in m.items() if k != "mIsLeader"}
            break
    return {"mReturnCode": 0, "mMessage": "", "mTriadLeader": leader,
            "mTriadMembers": [{k: v for k, v in m.items() if k != "mIsLeader"} for m in members]}


@route("game", "triads/joinablelist")
def triads_joinable(req, method, parts, body, query):
    key = _my_key_or_none(req)
    return {"mReturnCode": 0, "mMessage": "",
            "mTriads": world.WORLD.joinable_clans(key) if key else []}


@route("game", "triads/search")
def triads_search(req, method, parts, body, query):
    key = _my_key_or_none(req)
    name = parts[2] if len(parts) > 2 else ""
    return {"mReturnCode": 0, "mMessage": "",
            "mTriads": world.WORLD.search_clans(name, key=key)}


@route("game", "triads/triadmembership")
def triads_membership(req, method, parts, body, query):
    # triads/triadmembership/<id>/: membership info (GET) or leave (POST/DELETE).
    key = _my_key_or_none(req)
    clan_id = parts[2] if len(parts) > 2 else None
    if key is None or clan_id is None:
        return ok()
    if method in ("POST", "DELETE", "PUT"):
        world.WORLD.leave_clan(key, clan_id)
        return ok(mMessage="You left the triad.")
    _, clan = world.WORLD.clan_of(key)
    if clan is None or clan["id"] != clan_id:
        return ok(mReturnCode=1, mMessage="You are not a member of that triad.")
    return ok(mTriad=_clan_payload(clan, key=key))


@route("game", "triads/triad")
def triads_create_join(req, method, parts, body, query):
    """triads/triad            POST: create (body {"name":..., "tag":...})
       triads/triad/<id>/      GET: info, POST: join, DELETE: leave.
    """
    key = _my_key_or_none(req)
    if key is None:
        return ok(mReturnCode=1, mMessage="Log in first.")
    if len(parts) >= 3 and parts[2]:
        clan_id = parts[2]
        if method in ("POST", "PUT"):
            joined, message = world.WORLD.join_clan(key, clan_id)
            world.WORLD.sync_all()
            return ok(mReturnCode=0 if joined else 1, mMessage=message or "")
        if method == "DELETE":
            world.WORLD.leave_clan(key, clan_id)
            world.WORLD.sync_all()
            return ok(mMessage="You left the triad.")
        clan = world.WORLD._clan(clan_id)
        return ok(mTriad=_clan_payload(clan, key=key) if clan else None)
    if method in ("POST", "PUT"):
        data = _json(body)
        clan_id, result = world.WORLD.create_clan(key, data.get("name", ""), data.get("tag", ""))
        if clan_id is None:
            return ok(mReturnCode=1, mMessage=str(result))
        return ok(mTriad=_clan_payload(result, key=key))
    return ok(mTriad=None)


@route("game", "errands")
def errands(req, method, parts, body, query):
    return _errand_board()


@route("game", "completederrands")
def completed_errands(req, method, parts, body, query):
    return _errand_history()


@route("game", "turf/racketcountdowns")
def racket_countdowns(req, method, parts, body, query):
    # Timers for anything still being built or upgraded, so a restart mid-build recovers.
    with STATE.lock:
        _settle_turf()
        timers = [t for t in (_timer(r, with_uid=True) for r in _all_rackets(_player()["TurfBag"])) if t]
    return {"mReturnCode": 0, "mTimers": timers}


@route("game", "operation/list")
def operations(req, method, parts, body, query):
    # The client's own UFG::OperationInstances array (devdata/endpoints.txt,
    # "operation/list": mSecondsElapsed, mTotalSeconds, mOperationInstances). The
    # instances are the client's - it starts and ends them itself and reports the end
    # through operation/endoperation - so the list stays empty. The timer pair is part of
    # the same record, so it is answered too rather than left out.
    return {"mSecondsElapsed": 0, "mTotalSeconds": 0, "mOperationInstances": []}


# ---- commerce / accounts / social --------------------------------------------
# UFG::Currency: 0 = PriceInGame_Dirty (cash), 1 = PriceInGame_Clean (gold).
CURRENCY_DIRTY, CURRENCY_CLEAN = 0, 1
CURRENCY_BAG_KEY = {CURRENCY_DIRTY: "DirtyMoney", CURRENCY_CLEAN: "CleanMoney"}
# Item type -> (currency, price). Approximations: the original prices lived on the server.
STORE_PRICES = {
    "UFG::StoreClothing": (CURRENCY_DIRTY, 250),
    "UFG::StoreOutfit": (CURRENCY_DIRTY, 1500),
    "UFG::StoreVehicle": (CURRENCY_DIRTY, 4000),
    "UFG::VendorItem": (CURRENCY_DIRTY, 500),
    "UFG::StoreContactBundle": (CURRENCY_CLEAN, 100),
}


def _store_price(catalogue, item_uid):
    """(currency, price) of one catalogue item."""
    if catalogue["type"] == "UFG::StoreBundle":
        # A bundle of n packs: n times the pack price, 10% off for three, 20% off for five.
        currency, pack_price = STORE_PRICES["UFG::StoreContactBundle"]
        n = len(catalogue["packs"][item_uid])
        return currency, int(pack_price * n * (1 - 0.05 * (n - 1)))
    return STORE_PRICES[catalogue["type"]]


@route("commerce", "store")
def store(req, method, parts, body, query):
    # store/<store uid>: the catalogue is a bare array under "data", one record per item.
    # mCortexUID is the store item's UID as an UNSIGNED decimal string (a leading "-" reads
    # as 0). mStock -1 means unlimited; leaving the expiry fields out means "never".
    #
    # A store that has a screen must not be empty, or the client crashes:
    #   * clothing / outfit stores: the wardrobe screen shows its "empty" state without
    #     building its category tree, and the next button press reads a null pointer
    #     (TriadWars.exe!1406fcc48);
    #   * favour-pack stores: the favour shop builds its large tile from the first pack
    #     without checking that there is one (TriadWars.exe!14072240f);
    #   * pack bundle stores: the pack details screen takes its price from the 1x bundle
    #     of the selected pack without checking that it found one (TriadWars.exe!1406a34ec).
    catalogue = state.STORE_ITEMS.get(parts[1] if len(parts) > 1 else "")
    if catalogue is None:
        return {}
    items = []
    for uid in catalogue["items"]:
        currency, price = _store_price(catalogue, uid)
        items.append({"mCortexUID": uid, "mCurrency": currency, "mPrice": price,
                      "mFinalPrice": price, "mDiscountPercent": 0, "mStock": -1,
                      "mIsNew": False, "mFeatured": 0, "mFeatured2": 0})
    return ok(data=items)


@route("commerce", "coupons")
def coupons(req, method, parts, body, query):
    # The shared commerce wrapper reads mReturnCode/mMessage, then the list under "data".
    return {"mReturnCode": 0, "mMessage": "", "data": []}


@route("accounts", "friends")
def friends(req, method, parts, body, query):
    # accounts/friends: the client's friend list. Entry keys come from the exe's
    # reflection dump (mFriendAccountName/mFriendAvatarUrl/mFriendAccountID/
    # mRelationship/mSource/mPresence). StreetsOnline answers with the real
    # friends of the logged-in account; a logged-out server has none.
    key = _mp_req_account(req)
    if key is None:
        return {"mFriendInfos": []}
    infos = []
    for row in world.WORLD.friend_rows(key):
        infos.append({
            "mFriendAccountID": row["mAccountID"],
            "mFriendAccountName": row["mPlayerName"],
            "mFriendAvatarUrl": row["mAvatarURL"],
            "mRelationship": 0,          # 0 = friend
            "mSource": 0,
            "mPresence": 1 if row["mIsOnline"] else 0,
        })
    return {"mFriendInfos": infos}


def _mp_req_account(req):
    """The account behind this request (via the proxy set up by enter_account)."""
    return world.WORLD.key_of(_current_state())


# ---- game service: profile changes made during the intro flow ----------------
@route("game", "playerdata/name")
def player_name(req, method, parts, body, query):
    name = str(_json(body).get("name", "")).strip()
    if name:
        with STATE.lock:
            STATE.data["player"]["PlayerDataBag"]["Name"] = name[:32]
        STATE.save()
    return ok(mDataBags=STATE.player_bags(state.BAG_PLAYER))


@route("game", "turf/location")
def turf_location(req, method, parts, body, query):
    # turf/location/<site id 1..7>: the player picks which world site their turf occupies.
    # StreetsOnline: sites are exclusive between real players (the client has no
    # ownership UI); world.set_site honours the pick when the site is free and falls
    # back to the first free site, then re-syncs everyone's world map.
    site = _int(parts[2] if len(parts) > 2 else None, 1)
    target = _current_state()
    if world.WORLD.key_of(target):
        world.WORLD.set_site(target, site)
        world.WORLD.sync_all()
    elif 1 <= site <= len(state.TURF_LOCATIONS):
        with STATE.lock:
            STATE.data["player"]["TurfBag"]["Turf"]["LocationName"] = state.TURF_LOCATIONS[site - 1]
        STATE.save()
    return ok(mDataBags=STATE.player_bags(state.BAG_PLAYER | state.BAG_TURF))


@route("game", "enforcer/customization")
def enforcer_customization(req, method, parts, body, query):
    if method in ("POST", "PUT"):
        data = _json(body)
        bag = {
            "ScalingPresetCortexUID": str(data.get("mScalingPresetCortexUID", "0")),
            "ClothingOutfitCortexUID": str(data.get("mClothingOutfitCortexUID", "0")),
            "ClothingStoreItemUIDs": [str(u) for u in data.get("mClothingStoreItemUIDs", [])],
        }
        with STATE.lock:
            old = STATE.data["player"].get("CustomizationBag", {})
            for k in ("MeleeWeapon", "OneHandedWeapon", "TwoHandedWeapon"):
                if k in old:
                    bag[k] = old[k]
            STATE.data["player"]["CustomizationBag"] = bag
        STATE.save()
    return ok()


@route("game", "enforcer/weaponloadout")
def enforcer_weapon_loadout(req, method, parts, body, query):
    # enforcer/weaponloadout/<melee>/<one-handed>/<two-handed>
    ids = (parts[2:5] + ["0", "0", "0"])[:3]
    with STATE.lock:
        bag = STATE.data["player"].setdefault("CustomizationBag", {
            "ScalingPresetCortexUID": "0", "ClothingOutfitCortexUID": "0", "ClothingStoreItemUIDs": []})
        bag["MeleeWeapon"], bag["OneHandedWeapon"], bag["TwoHandedWeapon"] = ids
    STATE.save()
    return ok()


@route("game", "playerdata/defaultinventory")
def default_inventory(req, method, parts, body, query):
    with STATE.lock:
        STATE.data["default_inventory"] = parts[2] if len(parts) > 2 else ""
    STATE.save()
    return ok()


@route("game", "playerdata/eventlog")
def event_log(req, method, parts, body, query):
    return {"mServerUTC": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), "mEventResults": []}


@route("game", "playerdata/lastusedvehicle")
def last_used_vehicle(req, method, parts, body, query):
    with STATE.lock:
        STATE.data["player"]["PlayerDataBag"]["LastUsedVehicle"] = str(_int(parts[2] if len(parts) > 2 else None))
    STATE.save()
    return ok()


@route("game", "playerdata/preferfriendmatchmaking")
def prefer_friend_matchmaking(req, method, parts, body, query):
    return ok()


# ---- helpers shared by the metagame handlers -----------------------------------
def _player():
    return STATE.data["player"]


def _money(kind, delta=0):
    """Read (and optionally adjust) CleanMoney / DirtyMoney, which are stored as strings."""
    bag = _player()["CurrencyBag"]
    value = max(0, _int(bag.get(kind), 0) + delta)
    bag[kind] = str(value)
    return value


def _refresh_laundry():
    """Laundering runs on wall-clock time; keep the remaining seconds current."""
    pdb = _player()["PlayerDataBag"]
    done_at = STATE.data.get("laundry_done_at", 0)
    pdb["LaundrySecondsRemaining"] = max(0, int(done_at - time.time())) if pdb.get("LaunderedMoney") else 0
    return pdb


def _bags(mask):
    with STATE.lock:
        _refresh_laundry()
        _settle_turf()
    return STATE.player_bags(mask)


ALL_OWN = state.BAG_PLAYER | state.BAG_CURRENCY | state.BAG_TURF


# ---- social service: leaderboards ------------------------------------------------
LEADERBOARD_NAMES = {1: "Face", 2: "Raids", 3: "Experience"}


def _leaderboard(board_id):
    # StreetsOnline: rank every account on the server (Face / raid wins / XP);
    # with nobody logged in at all this stays the original single-row board.
    rows = world.WORLD.rankings(board_id)
    if not rows:
        pdb = _player()["PlayerDataBag"]
        value = pdb.get("Face", "0") if board_id == 1 else str(pdb.get("EnforcerXP", 0))
        rows = [{"mAccountID": pdb["AccountID"], "mUserName": pdb["Name"], "mAvatarURL": "",
                 "mRank": 1, "mValue": value, "mFormattedValue": value}]
    return {
        "mID": board_id,
        "mName": LEADERBOARD_NAMES.get(board_id, "Leaderboard %d" % board_id),
        "mDescription": "",
        "mType": "",
        "mLabel": "",
        "mDisplayOrder": board_id,
        "mResultSets": [{"mTimeFilter": t, "mPopulationFilter": p, "mResults": rows}
                        for t in range(4) for p in range(3)],
    }


@route("social", "leaderboards")
def leaderboards(req, method, parts, body, query):
    # leaderboards | leaderboards/rankings/<id>/near[/<account>] | .../start/<n>/count/<n>
    # | leaderboards/playersrankings[/<account>]
    if len(parts) >= 3 and parts[1] == "rankings":
        boards = [_leaderboard(_int(parts[2], 1))]
    else:
        boards = [_leaderboard(i) for i in sorted(LEADERBOARD_NAMES)]
    return {"mReturnCode": 0, "mServerStatus": "Up", "mLeaderboards": boards}


@route("social", "achievements")
def achievements(req, method, parts, body, query):
    return {"mReturnCode": 0, "mAchievements": []}


# ---- game service: progression -----------------------------------------------
@route("game", "playerdata/gainxp")
def gain_xp(req, method, parts, body, query):
    amount = max(0, _int(parts[2] if len(parts) > 2 else None))
    with STATE.lock:
        pdb = _player()["PlayerDataBag"]
        pdb["EnforcerXP"] = int(pdb.get("EnforcerXP", 0)) + amount
        xp = pdb["EnforcerXP"]
    STATE.save()
    # mCurrentXP must be a decimal STRING: the client only accepts a string here and reads
    # anything else as 0, which resets the enforcer to level 1 and then replays level-up
    # promotions endlessly once the data bag restores the real XP.
    return ok(mCurrentXP=str(xp), mDataBags=_bags(state.BAG_PLAYER))


@route("game", "playerdata/deathpenalty")
def death_penalty(req, method, parts, body, query):
    # Solo play: dying costs nothing.
    face = _player()["PlayerDataBag"].get("Face", "0")
    return ok(mCurrentFace=face, mFacePenalty="0", mDataBags=_bags(state.BAG_PLAYER))


@route("game", "playerdata/reset")
def reset_player(req, method, parts, body, query):
    return ok()


# ---- game service: money laundering -------------------------------------------
LAUNDRY_SECONDS = 60


@route("game", "turf/laundermoney")
def launder_money(req, method, parts, body, query):
    amount = max(0, _int(parts[2] if len(parts) > 2 else None))
    with STATE.lock:
        pdb = _player()["PlayerDataBag"]
        amount = min(amount, _money("DirtyMoney"))
        if amount:
            _money("DirtyMoney", -amount)
            pdb["LaunderedMoney"] = int(pdb.get("LaunderedMoney", 0)) + amount
            STATE.data["laundry_done_at"] = time.time() + LAUNDRY_SECONDS
        _refresh_laundry()
        laundered, remaining = pdb["LaunderedMoney"], pdb["LaundrySecondsRemaining"]
    STATE.save()
    return ok(mLaunderedMoney=laundered, mLaundrySecondsRemaining=remaining,
              mDataBags=_bags(state.BAG_PLAYER | state.BAG_CURRENCY))


@route("game", "turf/claimlaunderedmoney")
def claim_laundered_money(req, method, parts, body, query):
    with STATE.lock:
        pdb = _refresh_laundry()
        amount = 0
        if pdb.get("LaunderedMoney") and pdb["LaundrySecondsRemaining"] == 0:
            amount = int(pdb["LaunderedMoney"])
            pdb["LaunderedMoney"] = 0
            _money("CleanMoney", amount)
        clean = _money("CleanMoney")
    STATE.save()
    return ok(mAmount=amount, mNewCleanMoney=clean,
              mDataBags=_bags(state.BAG_PLAYER | state.BAG_CURRENCY))


# ---- game service: raids ------------------------------------------------------
def _raid_time():
    return ok(mCopResponseSeconds=300, mFavoursBonusSeconds=0, mFavoursPenaltySeconds=0)


@route("game", "raid/getraidtime")
def raid_time(req, method, parts, body, query):
    return _raid_time()


@route("game", "raid/startraid")
def raid_start(req, method, parts, body, query):
    with STATE.lock:
        STATE.data["raid"] = {"opponent": _int(parts[2] if len(parts) > 2 else None), "started": time.time()}
    STATE.save()
    # StreetsOnline: warn the defender when the site belongs to a real player.
    world.WORLD.raid_started(_current_state(), _int(parts[2] if len(parts) > 2 else None))
    return _raid_time()


@route("game", "raid/event")
def raid_event(req, method, parts, body, query):
    return ok()


@route("game", "raid/claimfromraidmutator")
def raid_claim_mutator(req, method, parts, body, query):
    return ok()


RAID_FAVOUR_COUNT = 2
PACK_FAVOUR_COUNT = 6        # the pack descriptions all add up to six items


def _award_raid_favours(player):
    """Pick the favours a successful raid pays out and add them to the player's bag.

    The results screen needs at least one: on the first open-world raid it runs in
    tutorial mode, where the Continue prompt only appears after the favour cards have been
    shown. With an empty list the screen never unlocks.
    """
    return _award_favours(player, RAID_FAVOUR_COUNT)


def _award_favours(player, count):
    """Add `count` upgrade favours the player does not have yet; returns their definition UIDs.

    What is owned is matched by the upgrade a card grants, not by its display name: the
    137 cards share 44 names across rarities ("Body Armor I" is a Common, a Rare and a
    VeryRare card), so a name test would hide cards the player does not own - and it
    hides the two FTPE-only cards, which share their names with ordinary ones. An
    unlocked profile (state.unlocked) is offered those two as well.
    """
    everything = state.unlocked(player)
    owned = {f["FavourDefinitionUID"] for f in player.setdefault("FavoursBag", [])}
    equipped = {u["Item1"] for u in player.get("EnforcerUpgradesBag", [])}
    have = {state.FAVOUR_UPGRADES[uid]["upgrade"] for uid in owned
            if uid in state.FAVOUR_UPGRADES}
    have |= equipped

    def fresh(uid, info):
        return (everything or not info["ftpe"]) and info["upgrade"] not in have

    def distinct(keep):
        # Every card grants its own upgrade, so that is the unit to offer once.
        by_upgrade = {}
        for uid, info in state.FAVOUR_UPGRADES.items():
            if keep(uid, info):
                by_upgrade.setdefault(info["upgrade"], uid)
        return list(by_upgrade.values())

    pool = distinct(lambda uid, info: fresh(uid, info) and info["name"].endswith(" I"))
    if len(pool) < count:
        pool = distinct(fresh)
    if len(pool) < count:
        # Nothing new left to hand out: repeats are better than an empty reward list.
        pool = distinct(lambda uid, info: everything or not info["ftpe"])
    picks = random.sample(pool, min(count, len(pool)))
    for uid in picks:
        player["FavoursBag"].append(state.favour_instance(_next_favour_id(player), uid))
    return picks


@route("game", "raid/endraid")
def raid_end(req, method, parts, body, query):
    # raid/endraid/<opponent index>/<a>/<b>. The meaning of the two trailing values is
    # not confirmed yet; a non-zero first value is treated as a successful raid.
    idx = _int(parts[2] if len(parts) > 2 else None)
    args = [_int(p) for p in parts[3:5]]
    success = bool(args and args[0])
    face_gain = 250 if success else 0
    dirty_gain = 5000 if success else 0
    with STATE.lock:
        pdb = _player()["PlayerDataBag"]
        pdb["Face"] = str(_int(pdb.get("Face"), 0) + face_gain)
        opps = STATE.data["opponents"]
        opp_data = opps[idx]["data"] if 0 <= idx < len(opps) else {}
        opp = opp_data.get("PlayerDataBag", {})
        # Every racket still standing on the target's turf is loot: a built-out site pays
        # more than a bare one (state.RAID_SAFE_DIRTY, reported as mDirtyMoneyGainedFromSafes).
        safe_gain = state.rival_racket_count(opp_data) * state.RAID_SAFE_DIRTY if success else 0
        _money("DirtyMoney", dirty_gain + safe_gain)
        if success and 0 <= idx < len(opps):
            # That site's turf needs time to recover; the world map counts it down from
            # mRemainingSeconds (state.RIVAL_RAID_COOLDOWN). A lost raid leaves it open,
            # and so does every raid on an unlocked profile (state.unlocked): its whole
            # roster stays on the map, which is what the menu's unlock promises.
            state.start_rival_cooldown(opps[idx], everything=state.unlocked(_player()))
        STATE.data.pop("raid", None)
        face = pdb["Face"]
        favours = _award_raid_favours(_player()) if success else []
    STATE.save()
    # StreetsOnline: when the raided turf belongs to a real player, they lose a
    # share of the take, the whole world sees that site enter its post-raid
    # cooldown, and the defender gets a private message about it.
    world.WORLD.raid_finished(_current_state(), idx, success, dirty_gain + safe_gain)
    return ok(
        mOpponentFaceGained="0",
        mOpponentAccountID=opp.get("AccountID", "0"),
        mOpponentXPLevel=1,
        mOpponentFace=opp.get("Face", "0"),
        mPlayerFaceGained=str(face_gain),
        mFaceGainedPenalty="0",
        mPlayerBonusFaceGained="0",
        mPlayerFace=face,
        mOpponentIndex=idx,
        mDirtyMoneyGained=dirty_gain,
        mDirtyMoneyGainedFromSafes=safe_gain,
        mSlotCooldownMinutes=0,
        mCommodityRewards=[],
        mSafeCommodityRewards=[],
        mFavoursAwarded=favours,          # favour definition UIDs, as strings
        mDataBags=_bags(ALL_OWN | state.BAG_FAVOURS),
    )


# ---- game service: turf management ---------------------------------------------
# mActionType tells the client's turf-result listener what kind of reply this is. It
# drives what the panel does next and, during the tutorial, whether the step advances:
# the "select your safehouse" step only moves on when a reply arrives with type 9.
#   Confirmed from the listener: 1 (shows the "units moved/sold" message),
#   4 (shows "racket destroyed"), 8 (racket info) and 9 (safehouse info).
#   The rest are inferred from how the listener groups them; see README.md.
ACTION_MOVE_TO_WAREHOUSE = 1
ACTION_START_CONSTRUCTION = 2
ACTION_UPGRADE_RACKET = 3
ACTION_REMOVE_RACKET = 4
ACTION_UPGRADE_SAFEHOUSE = 5
ACTION_UPGRADE_WAREHOUSE = 6
ACTION_UPGRADE_TEMPLE = 7
ACTION_RACKET_INFO = 8
ACTION_SAFEHOUSE_INFO = 9
ACTION_WAREHOUSE_INFO = 10
ACTION_TEMPLE_INFO = 11

# RacketState values the client acts on: 1 = under construction and 2 = upgrading (both
# make the building "busy"); anything else is idle. A busy racket carries a private
# "_ready_at" timestamp here; unknown keys are ignored by the client.
STATE_IDLE = 0
STATE_CONSTRUCTING = 1
STATE_UPGRADING = 2
MAX_LEVEL = 10
BUILD_POINT_CAP = 9          # the client clamps the safehouse level to this


def _tuning(key, level, default=7):
    table = state.METAGAME.get(key, [])
    return table[level] if 0 <= level < len(table) else default


def _all_rackets(turf):
    return [turf["Turf"]["Safehouse"], turf["Turf"]["Warehouse"], turf["Turf"]["Temple"]] + turf["Rackets"]


def _settle_turf(turf=None):
    """Finish any construction or upgrade whose timer has run out."""
    turf = turf or _player()["TurfBag"]
    now = time.time()
    changed = False
    for r in _all_rackets(turf):
        ready = r.get("_ready_at")
        if ready is not None and now >= ready:
            if r.get("RacketState") == STATE_UPGRADING:
                r["RacketLevel"] = min(MAX_LEVEL, int(r.get("RacketLevel", 1)) + 1)
            r["RacketState"] = STATE_IDLE
            del r["_ready_at"]
            r.pop("_total", None)
            changed = True
    return changed


def _seconds_left(racket):
    ready = racket.get("_ready_at") if racket else None
    return max(0, int(round(ready - time.time()))) if ready is not None else 0


def _start_timer(racket, new_state, seconds):
    racket["RacketState"] = new_state
    racket["_ready_at"] = time.time() + seconds
    racket["_total"] = seconds


# Client-side timers are keyed by (racket, type). When one runs out the client acts by type;
# type 0 re-requests turf/racketinfo for that racket, which is how it learns that a build or
# upgrade has finished (and how the "wait for construction" tutorial step gets released).
TIMER_REFRESH_RACKET = 0


def _timer(racket, with_uid=False):
    left = _seconds_left(racket)
    if left <= 0:
        return None
    entry = {"mRacketTimerType": TIMER_REFRESH_RACKET,
             "mTotalSeconds": int(racket.get("_total", left)), "mSecondsToCompletion": left}
    if with_uid:
        entry["mRacketTypeUID"] = racket["RacketTypeUID"]
    return entry


def _build_points(turf):
    """Mirror of the client's formula: safehouse level (plus one while it is upgrading),
    capped, minus the number of rackets on the turf. Empty lots are not listed."""
    safehouse = turf["Turf"]["Safehouse"]
    level = int(safehouse.get("RacketLevel", 1))
    if safehouse.get("RacketState") == STATE_UPGRADING:
        level += 1
    return max(0, min(level, BUILD_POINT_CAP) - len(turf["Rackets"]))


def _turf_action(racket=None, action=0):
    """Common reply for every turf/* action: the affected racket plus fresh bags."""
    timer = _timer(racket) if racket else None
    out = ok(mActionType=action, mSecondsToCompletion=_seconds_left(racket),
             mSecondaryRacketTypeUID="0", mRefundedRacketBossFavourUID="0", mCommodityMoved=0,
             mCommoditySold=0, mCommoditySoldEarnings=0, mTimers=[timer] if timer else [],
             mDataBags=_bags(ALL_OWN))
    if racket is not None:
        # mRacket carries the racket's fields; its type UID must sit at the ROOT of the
        # reply (the client reads it there, and only when mRacket is present). Without it
        # the result is tagged as racket 0 and the panel that asked never leaves "loading".
        out["mRacket"] = dict(racket)
        out["mRacketTypeUID"] = racket.get("RacketTypeUID", "0")
    return out


def _turf_error(message, action, racket=None):
    out = _turf_action(racket, action)
    out["mReturnCode"] = 1
    out["mMessage"] = message
    return out


def _find_racket(type_uid):
    turf = _player()["TurfBag"]
    for r in _all_rackets(turf):
        if r["RacketTypeUID"] == str(type_uid):
            return r
    return None


@route("game", "turf/startconstruction")
def turf_start_construction(req, method, parts, body, query):
    # turf/startconstruction/<racket type uid>/<block>/<slot>   build a new racket
    # turf/startconstruction/<racket type uid>/<n>              upgrade an existing one
    type_uid = parts[2] if len(parts) > 2 else "0"
    with STATE.lock:
        turf = _player()["TurfBag"]
        _settle_turf(turf)
        if len(parts) <= 4:
            racket = _find_racket(type_uid)
            if racket is None:
                return _turf_error("Racket not found.", ACTION_UPGRADE_RACKET)
            level = int(racket.get("RacketLevel", 1))
            if level >= MAX_LEVEL:
                return _turf_error("The Racket is at the max level already.", ACTION_UPGRADE_RACKET, racket)
            if racket.get("RacketState") in (STATE_CONSTRUCTING, STATE_UPGRADING):
                return _turf_error("Racket is in the incorrect state for the operation.",
                                   ACTION_UPGRADE_RACKET, racket)
            _money("DirtyMoney", -_tuning("mRacketUpgradeCosts", level, 0))
            _start_timer(racket, STATE_UPGRADING, _tuning("mRacketUpgradeTimes", level))
            action = ACTION_UPGRADE_RACKET
        else:
            block, slot = _int(parts[3]), _int(parts[4])
            rtype = state.RACKET_TYPES.get(type_uid)
            if rtype is None or rtype.get("mIsEmptyType"):
                return _turf_error("Inputs to the Server are Invalid.", ACTION_START_CONSTRUCTION)
            if _build_points(turf) <= 0:
                return _turf_error("You have reached the max rackets per turf.", ACTION_START_CONSTRUCTION)
            racket = state.racket_instance(type_uid, 1, block, slot, STATE_CONSTRUCTING)
            _start_timer(racket, STATE_CONSTRUCTING, _tuning("mRacketBuildTimes", 1))
            turf["Rackets"] = [r for r in turf["Rackets"]
                               if (r["BlockIndex"], r["SlotIndex"]) != (block, slot)]
            turf["Rackets"].append(racket)
            turf["Turf"]["RacketsBuilt"] = str(_int(turf["Turf"].get("RacketsBuilt"), 0) + 1)
            action = ACTION_START_CONSTRUCTION
    STATE.save()
    return _turf_action(racket, action)


@route("game", "turf/removeracket")
def turf_remove_racket(req, method, parts, body, query):
    target = parts[2] if len(parts) > 2 else "0"
    with STATE.lock:
        turf = _player()["TurfBag"]
        _settle_turf(turf)
        racket = next((r for r in turf["Rackets"] if r["RacketTypeUID"] == target), None)
        if racket is None:
            return _turf_error("Racket not found.", ACTION_REMOVE_RACKET)
        turf["Rackets"].remove(racket)
    STATE.save()
    return _turf_action(racket, ACTION_REMOVE_RACKET)


def _upgrade(key, action, cost_table, time_table):
    with STATE.lock:
        turf = _player()["TurfBag"]
        _settle_turf(turf)
        racket = turf["Turf"][key]
        level = int(racket.get("RacketLevel", 1))
        if level >= MAX_LEVEL:
            return _turf_error("The Racket is at the max level already.", action, racket)
        if racket.get("RacketState") in (STATE_CONSTRUCTING, STATE_UPGRADING):
            return _turf_error("Racket is in the incorrect state for the operation.", action, racket)
        cost = _tuning(cost_table, level, 0)
        if _money("DirtyMoney") < cost:
            return _turf_error("The user doesn't have enough money to upgrade the Racket.", action, racket)
        _money("DirtyMoney", -cost)
        _start_timer(racket, STATE_UPGRADING, _tuning(time_table, level))
    STATE.save()
    return _turf_action(racket, action)


@route("game", "turf/upgradesafehouse")
def turf_upgrade_safehouse(req, method, parts, body, query):
    return _upgrade("Safehouse", ACTION_UPGRADE_SAFEHOUSE, "mSafehouseUpgradeCosts", "mSafehouseUpgradeTimes")


@route("game", "turf/upgradewarehouse")
def turf_upgrade_warehouse(req, method, parts, body, query):
    return _upgrade("Warehouse", ACTION_UPGRADE_WAREHOUSE, "mWarehouseUpgradeCosts", "mWarehouseUpgradeTimes")


@route("game", "turf/upgradetriadtemple")
def turf_upgrade_temple(req, method, parts, body, query):
    return _upgrade("Temple", ACTION_UPGRADE_TEMPLE, "mTriadTempleUpgradeCosts", "mTriadTempleUpgradeTimes")


def _info(racket, action):
    with STATE.lock:
        changed = _settle_turf()
    if changed:
        STATE.save()
    return _turf_action(racket, action)


@route("game", "turf/racketinfo")
def turf_racket_info(req, method, parts, body, query):
    return _info(_find_racket(parts[2] if len(parts) > 2 else "0"), ACTION_RACKET_INFO)


@route("game", "turf/safehouseinfo")
def turf_safehouse_info(req, method, parts, body, query):
    return _info(_player()["TurfBag"]["Turf"]["Safehouse"], ACTION_SAFEHOUSE_INFO)


@route("game", "turf/warehouseinfo")
def turf_warehouse_info(req, method, parts, body, query):
    return _info(_player()["TurfBag"]["Turf"]["Warehouse"], ACTION_WAREHOUSE_INFO)


@route("game", "turf/triadtempleinfo")
def turf_temple_info(req, method, parts, body, query):
    return _info(_player()["TurfBag"]["Turf"]["Temple"], ACTION_TEMPLE_INFO)


@route("game", "turf/movetowarehouse")
def turf_move_to_warehouse(req, method, parts, body, query):
    return _turf_action(action=ACTION_MOVE_TO_WAREHOUSE)


# ---- game service: single opponent / profiles -----------------------------------
@route("game", "playerdata/opponent")
def opponent(req, method, parts, body, query):
    # playerdata/opponent/<player data id>: same reply shape as playerdata/opponents.
    infos, bags = STATE.opponents()
    wanted = parts[2] if len(parts) > 2 else ""
    keep = [i for i, info in enumerate(infos) if info["mPlayerDataID"] == wanted]
    if keep:
        infos, bags = [infos[i] for i in keep], [bags[i] for i in keep]
    return {"mOpponents": infos, "mOpponentDataBags": bags}


def _profile(player, is_ai, stats=None):
    pdb = player["PlayerDataBag"]
    xp = int(pdb.get("EnforcerXP", 0))
    levels = state.XP_LEVELS
    level = max(1, sum(1 for need in levels if xp >= need))
    stats = stats or {}
    return ok(
        mAccountID=pdb["AccountID"], mPlayerName=pdb["Name"], mXP=xp, mXPLevel=level,
        mFace=pdb.get("Face", "0"),
        mRaidAttempts=int(stats.get("attempts", 0)), mRaidSuccesses=int(stats.get("successes", 0)),
        mRacketsCompleted=0,
        mTotalTurfPointsPossible=0, mTurfPoints=0, mRaidFaceEarned="0",
        mExportFaceEarned=str(player.get("ExportBag", {}).get("Face", 0)),
        mAvatarURL=pdb.get("AvatarUrl", ""), mIsAI=is_ai, mUpgrades=[], mWeaponResults=[],
    )


def _find_player(player_id):
    """Locate a profile by PlayerDataID/AccountID: own profile, then rivals, then world."""
    if player_id in (_player()["PlayerDataBag"]["PlayerDataID"], _player()["PlayerDataBag"]["AccountID"]):
        return _player(), False, _current_state().data.get("raid_stats")
    for o in STATE.data["opponents"]:
        pdb = o["data"]["PlayerDataBag"]
        if player_id in (pdb["PlayerDataID"], pdb["AccountID"]):
            # A real player's profile is served live, with their raid record.
            st = world.WORLD.accounts.get(o.get("real"))
            if st is not None:
                return st.data["player"], False, st.data.get("raid_stats")
            return o["data"], True, None
    found = world.WORLD.find_by_id(player_id)
    if found is not None:
        return found, False, None
    return _player(), False, None


@route("game", "profile/playerdata")
def profile(req, method, parts, body, query):
    return _profile(*_find_player(parts[2] if len(parts) > 2 else ""))


@route("game", "profile/playerdatabyplayerdataid")
def profile_by_id(req, method, parts, body, query):
    return _profile(*_find_player(parts[2] if len(parts) > 2 else ""))


@route("game", "playerdata/addfriendbyplayername")
def add_friend_by_name(req, method, parts, body, query):
    # StreetsOnline: instant mutual friendship with the named enforcer (the
    # client only reads mReturnCode/mMessage from this reply).
    key = _mp_req_account(req)
    data = _json(body)
    name = data.get("name") or data.get("playerName") or data.get("mName") or ""
    if key is None or not name:
        return ok()
    target, message = world.WORLD.add_friend_by_name(key, name)
    return ok(mMessage=message or "")


@route("accounts", "friends/remove")
def remove_friend(req, method, parts, body, query):
    # accounts/friends/remove/<account id>
    key = _mp_req_account(req)
    if key is not None and len(parts) > 2:
        who = str(parts[2])
        target = None
        for other in world.WORLD.friends_of(key):
            if world.WORLD.accounts[other].data["player"]["PlayerDataBag"].get("AccountID") == who:
                target = other
        world.WORLD.remove_friend(key, target or who)
    return ok()


@route("accounts", "friends/inviteresponse")
def friend_invite_response(req, method, parts, body, query):
    # accounts/friends/inviteresponse/<account id>/<accepted>: v1 friendships are
    # instant (addfriendbyplayername), so there is no pending request to answer.
    return ok()


@route("game", "metagame/buyopponentintel")
def buy_opponent_intel(req, method, parts, body, query):
    return ok(mDataBags=_bags(ALL_OWN))


# ---- game service: favours, informants, upgrades, inventory ----------------------
def _ok_bags(**extra):
    return ok(mDataBags=_bags(ALL_OWN), **extra)


@route("game", "favours/usefavour")
def use_favour(req, method, parts, body, query):
    # favours/usefavour/<favour instance id>. The reply must name the favour's *definition*
    # UID inside mFavourUsageResult: the client stores it and the UI later resolves it to a
    # FavourType, crashing on a UID that does not resolve.
    ident = parts[2] if len(parts) > 2 else ""
    with STATE.lock:
        player = _player()
        favours = player.setdefault("FavoursBag", [])
        fav = next((f for f in favours if f["FavourID"] == ident), None)
        if fav is None:
            return ok(mReturnCode=1, mMessage="Favour not owned", mDataBags=_bags(UPGRADE_BAGS))
        favours.remove(fav)
        definition = fav["FavourDefinitionUID"]
        info = state.FAVOUR_UPGRADES.get(definition)
        if info:
            # An upgrade favour unlocks its enforcer upgrade; it is owned but not yet slotted.
            owned = player.setdefault("EnforcerUpgradesBag", [])
            if not any(u["Item1"] == info["upgrade"] for u in owned):
                owned.append({"Item1": info["upgrade"], "Item2": None})
    STATE.save()
    return ok(mDataBags=_bags(UPGRADE_BAGS), mFavourUsageResult={"mUsedFavourUid": definition})


@route("game", "favours/sellfavours")
def sell_favours(req, method, parts, body, query):
    return _ok_bags()


@route("game", "informants")
def informants(req, method, parts, body, query):
    return _ok_bags()


def _next_favour_id(player):
    return state.next_favour_id(player)


def _informant_favour(informant_uid):
    """Give the player the favour an informant (contact) hands out.

    The reply names the favour's definition UID at the root; the client resolves it to a
    FavourType for the "favour received" card. The turf intro's contact step polls for an
    owned favour whose definition is named FTPE_01, so the favour stays in the bag until
    the client uses it.
    """
    informant = state.INFORMANT_TYPES.get(str(informant_uid))
    if informant is None:
        return ok(mReturnCode=1, mMessage="Informant not found.", FavourDefinitionUID="0",
                  mDataBags=_bags(FAVOUR_BAGS))
    first = informant.get("mFirstFavourType") or {}
    definition = first.get("$handle") if isinstance(first, dict) else None
    if not definition:
        return ok(mReturnCode=1, mMessage="This contact has nothing for you.",
                  FavourDefinitionUID="0", mDataBags=_bags(FAVOUR_BAGS))
    price = informant.get("mPrice") or {}
    cost = int(price.get("mAmount") or 0)
    kind = "CleanMoney" if "Clean" in str(price.get("mCurrencyType")) else "DirtyMoney"
    with STATE.lock:
        player = _player()
        if cost and _money(kind) < cost:
            return ok(mReturnCode=1, mMessage="You can't afford this contact.",
                      FavourDefinitionUID="0", mDataBags=_bags(FAVOUR_BAGS))
        if cost:
            _money(kind, -cost)
        favours = player.setdefault("FavoursBag", [])
        favours.append(state.favour_instance(_next_favour_id(player), definition))
    STATE.save()
    return ok(mMessage="Favor collected successfully.", FavourDefinitionUID=str(definition),
              mDataBags=_bags(FAVOUR_BAGS))


@route("game", "informants/buyfrominformanttype")
def buy_from_informant_type(req, method, parts, body, query):
    # informants/buyfrominformanttype/<InformantType uid>
    return _informant_favour(parts[2] if len(parts) > 2 else "0")


@route("game", "informants/claimfrominformant")
def claim_from_informant(req, method, parts, body, query):
    # informants/claimfrominformant/<informant id>. No informant instances are tracked, so
    # the id is accepted when it is an InformantType uid.
    return _informant_favour(parts[2] if len(parts) > 2 else "0")


UPGRADE_BAGS = (state.BAG_PLAYER | state.BAG_CURRENCY | state.BAG_FAVOURS
                | state.BAG_ENFORCER_UPGRADES)
FAVOUR_BAGS = UPGRADE_BAGS | state.BAG_INVENTORY


def _find_upgrade_favour(ident):
    """Locate an owned upgrade favour by instance id, definition UID or upgrade UID."""
    for fav in _player().setdefault("FavoursBag", []):
        info = state.FAVOUR_UPGRADES.get(fav["FavourDefinitionUID"])
        if info and ident in (fav["FavourID"], fav["FavourDefinitionUID"], info["upgrade"]):
            return fav, info
    return None, None


@route("game", "playerdata/equipenforcerupgrade")
def equip_enforcer_upgrade(req, method, parts, body, query):
    # playerdata/equipenforcerupgrade/<slot>/<enforcer upgrade uid>. Owned upgrades live in
    # EnforcerUpgradesBag as {Item1: upgrade uid, Item2: slot}; Item2 is null while the
    # upgrade is unlocked but not slotted (the client reads null as slot -1).
    slot = _int(parts[2] if len(parts) > 2 else None)
    ident = parts[3] if len(parts) > 3 else ""
    with STATE.lock:
        player = _player()
        owned = player.setdefault("EnforcerUpgradesBag", [])
        entry = next((u for u in owned if u["Item1"] == ident), None)
        if entry is None:
            # Tolerate being handed a still-unused favour: unlock it on the spot.
            fav, info = _find_upgrade_favour(ident)
            if fav is None:
                return ok(mReturnCode=1, mMessage="Upgrade not owned", mDataBags=_bags(UPGRADE_BAGS))
            player["FavoursBag"].remove(fav)
            entry = {"Item1": info["upgrade"], "Item2": None}
            owned.append(entry)
        for other in owned:
            if other is not entry and other["Item2"] == slot:
                other["Item2"] = None
        entry["Item2"] = slot
    STATE.save()
    return ok(mDataBags=_bags(UPGRADE_BAGS))


@route("game", "playerdata/unequipenforcerupgrade")
def unequip_enforcer_upgrade(req, method, parts, body, query):
    # playerdata/unequipenforcerupgrade/<slot>: the upgrade stays owned but leaves its slot.
    slot = _int(parts[2] if len(parts) > 2 else None)
    with STATE.lock:
        for u in _player().setdefault("EnforcerUpgradesBag", []):
            if u["Item2"] == slot:
                u["Item2"] = None
    STATE.save()
    return ok(mDataBags=_bags(UPGRADE_BAGS))


@route("game", "playerdata/sellenforcerupgrade")
def sell_enforcer_upgrade(req, method, parts, body, query):
    # playerdata/sellenforcerupgrade/<enforcer upgrade uid>: drop an owned upgrade.
    ident = parts[2] if len(parts) > 2 else ""
    with STATE.lock:
        owned = _player().setdefault("EnforcerUpgradesBag", [])
        owned[:] = [u for u in owned if u["Item1"] != ident]
    STATE.save()
    return ok(mDataBags=_bags(UPGRADE_BAGS))


@route("game", "enforcer/sellinventoryitem")
def sell_inventory_item(req, method, parts, body, query):
    return _ok_bags()


@route("game", "itemkey/unlock")
def item_key_unlock(req, method, parts, body, query):
    return ok(mReturnCode=1, mMessage="Item keys are not available on the local server.")


@route("game", "purchase")
def purchase(req, method, parts, body, query):
    # purchase/<store uid>/<store item uid>. Unlike the other action endpoints, the reply
    # nests everything under "data": the bags as data.mDataBags and the bought item's UID as
    # data.CortexUID. data.ItemContext lists what a pack held:
    #   * a pack bundle (what the favour shop actually sells): one record per pack,
    #     {"StoreItemIDStr": pack uid, "FavourResults": [{"FavourDefinitionUIDString": uid}, ...]};
    #   * a bare pack: one {"FavourDefinitionUIDString": uid} per favour.
    # Packs are opened on the spot. What the real packs held was decided by the server; here
    # every pack holds upgrade favours, the kind this server can honour.
    #
    # Everything with mPurchaseOperation "AddToInventory" - clothing, outfits, vehicles -
    # goes into the InventoryBag, which is what the client reads to decide that the player
    # owns it. An outfit also goes straight onto the player: its pieces are what the client
    # draws, so buying "Swat Uniform" makes the player look like one without a trip to the
    # wardrobe. The vendor items are pure currency transactions and store nothing.
    store_uid, item_uid = (parts[1:3] + ["", ""])[:2]
    catalogue = state.STORE_ITEMS.get(store_uid)
    if catalogue is None or item_uid not in catalogue["items"]:
        return _ok_bags()
    currency, price = _store_price(catalogue, item_uid)
    data = {"CortexUID": item_uid}
    worn = False
    with STATE.lock:
        player = _player()
        if _money(CURRENCY_BAG_KEY[currency]) < price:
            return ok(mReturnCode=1, mMessage="You can't afford this item.")
        _money(CURRENCY_BAG_KEY[currency], -price)

        def open_pack():
            return [{"FavourDefinitionUIDString": uid}
                    for uid in _award_favours(player, PACK_FAVOUR_COUNT)]

        if catalogue["type"] == "UFG::StoreBundle":
            data["ItemContext"] = [{"StoreItemIDStr": pack, "FavourResults": open_pack()}
                                   for pack in catalogue["packs"][item_uid]]
        elif catalogue["type"] == "UFG::StoreContactBundle":
            data["ItemContext"] = open_pack()
        elif catalogue["type"] != "UFG::VendorItem":
            bag = player.setdefault("InventoryBag", [])
            pieces = (catalogue.get("pieces") or {}).get(item_uid) or []

            def store(uid):
                if not any(i.get("StoreItemID") == uid for i in bag):
                    next_id = max([7000] + [_int(i.get("InventoryItemID")) for i in bag]) + 1
                    bag.append(state.inventory_item(next_id, uid,
                                                    player["PlayerDataBag"]["AccountID"]))

            store(item_uid)
            if catalogue["type"] == "UFG::StoreOutfit":
                for piece in pieces:
                    store(piece)
                custom = player.setdefault("CustomizationBag", state.new_customization_bag())
                custom["ClothingOutfitCortexUID"] = item_uid
                if pieces:
                    custom["ClothingStoreItemUIDs"] = list(pieces)
                worn = True
    STATE.save()
    mask = ALL_OWN | state.BAG_INVENTORY | state.BAG_FAVOURS
    if worn:
        mask |= state.BAG_CUSTOMIZATION
    data["mDataBags"] = _bags(mask)
    return ok(data=data)


# ---- game service: black market --------------------------------------------------
@route("game", "blackmarket/quotes")
def blackmarket_quotes(req, method, parts, body, query):
    # The reply is a bare ARRAY of quotes: the client indexes the root value directly, and
    # an object here (even {"mReturnCode": 0}) crashes it.
    quotes = []
    for c in state.COMMODITIES:
        if c.get("mVirtualCommodity"):
            continue
        floor, ceiling = float(c.get("mFloorPrice") or 0), float(c.get("mCeilingPrice") or 0)
        sell = (floor + ceiling) / 2.0
        buy = sell * (1.0 + float(c.get("mMarkUp") or 0))
        quotes.append({
            "CommodityName": c.get("mDisplayName", ""),
            "CommodityUID": c["$uid"],
            "BuyPrice": buy,
            "DiscountedBuyPrice": buy,
            "SellPrice": sell,
            "BonusSellPrice": sell,
            "AmountInMarket": int(c.get("mFloorUnits") or 0),
        })
    return quotes


@route("game", "blackmarket")
def blackmarket_trade(req, method, parts, body, query):
    return _ok_bags(AmountPaid=0, AmountBought=0, AmountEarned=0, AmountSold=0)


# ---- game service: operations, exports, encounters, crime scenes, errands, trials --
@route("game", "operation/endoperation")
def end_operation(req, method, parts, body, query):
    # operation/endoperation/<operation name>/<completed>/<successful>: the client has
    # finished one of the game's open-world activities (Catch, Defeat, Photo, Deliver,
    # Collect, Destroy, Hijack - its own UFG::OperationType objects). The activity is the
    # client's; the payout is ours, from the game's face/money ladders at the player's
    # level. A failed run pays nothing.
    name = parts[2] if len(parts) > 2 else ""
    successful = _int(parts[4] if len(parts) > 4 else None, 1) != 0
    with STATE.lock:
        paid = state.pay_operation_reward(_player(), name, successful)
        STATE.save()
    if paid["amount"]:
        print("operation: %s %s -> +%d %s" % (paid["operation"],
                                              "ok" if successful else "failed",
                                              paid["amount"], paid["kind"]), flush=True)
    return _ok_bags(mRewardType=paid["reward_type"],
                    mReward=str(paid["amount"]), mOperation=paid["operation"],
                    mSuccessful=paid["successful"])


@route("game", "export/startmission")
def export_start(req, method, parts, body, query):
    # export/startmission/<mission uid>: the client has begun one of its export missions.
    # Nothing is decided here - the mission, its commodity and its route are the client's -
    # but the attempt is counted, which is what the hourly cap below works from.
    mission = parts[2] if len(parts) > 2 else "0"
    with STATE.lock:
        bag = state.start_export_mission(_player(), mission)
        STATE.save()
    print("export: mission %s started (%d attempted)" % (mission, bag["Attempted"]),
          flush=True)
    return _ok_bags()


@route("game", "export/endmission")
def export_end(req, method, parts, body, query):
    # export/endmission/<mission uid>/<result>: one of the client's export missions has
    # finished. state.pay_export_mission pays the game's own money and face ladders and
    # keeps the totals the profile screen reads back as mExportFaceEarned.
    mission = parts[2] if len(parts) > 2 else "0"
    success = _int(parts[3] if len(parts) > 3 else None) != 0
    with STATE.lock:
        paid = state.pay_export_mission(_player(), mission, success)
        STATE.save()
    if paid["money"] or paid["face"]:
        print("export: mission %s delivered -> +%d dirty money, +%d face (%d done)"
              % (mission, paid["money"], paid["face"], paid["completed"]), flush=True)
    elif success and paid["capped"]:
        print("export: mission %s delivered, but the hourly export cap is full" % mission,
              flush=True)
    return _ok_bags(mFaceReward=paid["face"], mMoneyReward=paid["money"])


@route("game", "worldencounter/endencounter")
def end_world_encounter(req, method, parts, body, query):
    # worldencounter/endencounter/<encounter type>/<result>: one of the client's own
    # random street events has finished. It pays face from the game's low ladder; the
    # reply carries the same mRewardType/mReward pair the activity payouts use.
    kind = parts[2] if len(parts) > 2 else "?"
    result = _int(parts[3] if len(parts) > 3 else None, 1)
    with STATE.lock:
        paid = state.pay_world_encounter_reward(_player(), result)
        STATE.save()
    if paid["amount"]:
        print("world encounter: %s -> +%d %s" % (kind, paid["amount"], paid["kind"]))
    return _ok_bags(mRewardType=paid["reward_type"], mReward=str(paid["amount"]))


# ---- game service: jobs ("errands") ------------------------------------------------
# game/errands hands out a board of up to three jobs a day. The client evaluates an
# errand's completion conditions itself - they are its own stat counters - reports the
# job with errands/end/<slot> and collects the reward with errands/claimreward/<slot>.
# The board is rebuilt once a day (UTC) and survives restarts in state.json.
def _utc_string(ts=None):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(time.time() if ts is None else ts))


def _job_slot(board, index):
    for slot in board["Slots"]:
        if slot and int(slot.get("SlotIndex", -1)) == index:
            return slot
    return None


def _job_payload(slot):
    """A GameService ErrandSlotData record.

    The state and start time are written both inside mErrand and at the root: which of
    the two the client reads is not confirmed (its errands/change parser reads mErrand
    and then mState through a helper), and members it does not declare are ignored.
    """
    inner = {
        "mState": int(slot.get("State", state.ERRAND_ACTIVE)),
        "mTimeBegun": _utc_string(slot.get("Begun") or time.time()),
        "mErrandUID": str(slot["ErrandUID"]),
        "mFavourCortexUIDs": [str(u) for u in slot.get("Favours") or []],
        "mFavourPackCortexUID": str(slot.get("Pack") or "0"),
    }
    payload = {
        "mSlotIndex": int(slot.get("SlotIndex", 0)),
        "mErrand": inner,
        "mErrandUID": inner["mErrandUID"],
        "mState": inner["mState"],
        "mTimeBegun": inner["mTimeBegun"],
        "mFavourCortexUIDs": inner["mFavourCortexUIDs"],
        "mFavourPackCortexUID": inner["mFavourPackCortexUID"],
    }
    # With the game installed, Reflection.rdb names the real members of this class:
    # anything above it does not declare is dropped and 64-bit values are stringified.
    return schema.conform(payload, "GameService ErrandSlotData")


def _errand_board():
    with STATE.lock:
        board = state.refresh_errands(_player())
        jobs = [_job_payload(s) for s in board["Slots"] if s]
        seconds = state.seconds_to_refresh()
    STATE.save()
    return ok(mErrands=jobs, mSecondsToRefresh=seconds, mServerUTC=_utc_string())


def _completed_payload(player, entry):
    payload = {
        "CompletedErrandID": str(entry["uid"]),
        "PlayerDataID": player["PlayerDataBag"]["PlayerDataID"],
        "mErrandUID": str(entry["uid"]),
        "mTimesCompleted": int(entry["times"]),
        "mLastUpdated": _utc_string(entry["last"]),
    }
    return schema.conform(payload, "GameService CompletedErrandSlotData")


def _errand_history():
    with STATE.lock:
        player = _player()
        records = [_completed_payload(player, e) for e in state.completed_errands(player)]
    # The response class's own member name is not in the client's string table (its
    # callbacks only name the record type), so the list is offered under both likely
    # names; the client ignores the one it does not declare.
    return ok(mErrands=records, mCompletedErrands=records, mServerUTC=_utc_string())


def _errand_end(index):
    with STATE.lock:
        player = _player()
        board = state.refresh_errands(player)
        if _job_slot(board, index) is None:
            return ok(mReturnCode=1, mMessage="There is no job in that slot.",
                      mSlotIndex=index, mServerUTC=_utc_string())
        slot = state.end_errand(player, index)
        payload = _job_payload(slot)
    STATE.save()
    return ok(mSlotIndex=index, mErrand=payload["mErrand"], mErrandUID=payload["mErrandUID"],
              mState=payload["mState"], mTimeBegun=payload["mTimeBegun"],
              mServerUTC=_utc_string())


def _errand_claim(index):
    with STATE.lock:
        player = _player()
        state.refresh_errands(player)
        slot, paid, reason = state.claim_errand(player, index)
        if slot is None:
            return ok(mReturnCode=1, mMessage=reason, mFavourCortexUIDs=[],
                      mFavourPackCortexUID="0", mDataBags=_bags(ALL_OWN | state.BAG_FAVOURS))
        bags = _bags(ALL_OWN | state.BAG_FAVOURS)
        payload = _job_payload(slot)
    STATE.save()
    return ok(mSlotIndex=index, mErrand=payload["mErrand"], mErrandUID=payload["mErrandUID"],
              mState=payload["mState"], mRewardType=paid["reward_type"],
              mFavourCortexUIDs=[str(u) for u in paid["favours"]],
              mFavourPackCortexUID=str(paid["pack"]), mDataBags=bags)


def _errand_change(index):
    with STATE.lock:
        player = _player()
        state.refresh_errands(player)
        slot, reason = state.change_errand(player, index)
        if slot is None:
            return ok(mReturnCode=1, mMessage=reason, mServerUTC=_utc_string())
        payload = _job_payload(slot)
    STATE.save()
    return ok(mSlotIndex=index, mErrand=payload["mErrand"], mErrandUID=payload["mErrandUID"],
              mState=payload["mState"], mTimeBegun=payload["mTimeBegun"],
              mServerUTC=_utc_string())


# ---- game service: challenges ("community trials") ---------------------------------
def _trial_uid(bag):
    return state.trial_instance_id(bag)


def _trial_containers(bag):
    """Previous / current / next UFG::TrialContainer cards."""
    count = max(1, len(state.CHALLENGES))
    span = state.CHALLENGE_ROTATION_SECONDS
    index = bag["Index"] % count

    def card(offset, start, end):
        if not state.CHALLENGES:
            return {}
        slot = index + offset
        card_data = state.trial_container(bag, state.CHALLENGES[slot % count], start, end,
                                          slot % count)
        return schema.conform(card_data, "UFG::TrialContainer")

    return {
        "mPreviousContainer": card(-1, bag["Start"] - span, bag["Start"]),
        "mCurrentContainer": card(0, bag["Start"], bag["End"]),
        "mNextContainer": card(1, bag["End"], bag["End"] + span),
    }


def _trial_report(value=None):
    with STATE.lock:
        player = _player()
        bag, challenge, report = state.trial_snapshot(player, value)
        containers = _trial_containers(bag)
        tiers = (challenge or {}).get("tiers") or []
        rewards = []
        for tier_index in report["reached"]:
            tier = tiers[tier_index]
            tuner_uid = str(tier.get("tuner") or "")
            rewards.append(schema.conform({
                "mGameRewardTunerName": tuner_uid,
                "mReward": state.CHALLENGE_TUNERS.get(tuner_uid, {}),
                "mRewardIndex": tier_index,
                "mTarget": int(tier.get("target", 0)),
            }, "UFG::TrialReward"))
        top = str(tiers[report["reached"][-1]].get("tuner") or "") if report["reached"] else ""
        progress = {
            "mTrial": (challenge or {}).get("name", ""),
            "mTrialInstance": _trial_uid(bag),
            "mProgress": int(report["progress"]),
            "mTarget": int(report["target"]),
            "mTrialStartSeconds": int(bag["Start"]),
            "mTrialEndSeconds": int(bag["End"]),
            "mOptedIn": bool(report["opted_in"]),
            "mCompleted": bool(report["target"] and report["progress"] >= report["target"]),
            "mRewardList": rewards,
        }
        progress.update(containers)
        progress = schema.conform(progress, "UFG::TrialPlayerProgress")
        for reward in report["granted"]:
            print("challenge: tier %d paid %s (%s)"
                  % (reward["index"], reward["paid"], reward["amount"]), flush=True)
        bags = _bags(ALL_OWN | state.BAG_FAVOURS)
    STATE.save()
    return ok(mPlayerProgress=progress, mRewardList=rewards, mGameRewardTunerName=top,
              mReward=state.CHALLENGE_TUNERS.get(top, {}), mDataBags=bags)


@route("game", "errands/end")
def errand_end(req, method, parts, body, query):
    return _errand_end(_int(parts[2] if len(parts) > 2 else None, -1))


@route("game", "errands/claimreward")
def errand_claim(req, method, parts, body, query):
    return _errand_claim(_int(parts[2] if len(parts) > 2 else None, -1))


@route("game", "errands/change")
def errand_change(req, method, parts, body, query):
    return _errand_change(_int(parts[2] if len(parts) > 2 else None, -1))


@route("game", "trial")
def trial_progress(req, method, parts, body, query):
    # trial/reportprogress/<value>: the client reports its own challenge progress here
    # and expects the same report trialsscreenvisits gets back.
    return _trial_report(_int(parts[2] if len(parts) > 2 else None, None))


@route("game", "trialinstance")
def trial_instance(req, method, parts, body, query):
    return _trial_report()


@route("game", "trialinstance/optin")
def trial_optin(req, method, parts, body, query):
    # trialinstance/optin/<trial instance id>/<trial name>. The client keys the result
    # by the trial's own name, so the reply carries "<name>": true.
    ident = parts[2] if len(parts) > 2 else ""
    name = parts[3] if len(parts) > 3 else ""
    with STATE.lock:
        bag = state.trials(_player())
        bag["OptedIn"] = state.TRIAL_OPT_IN
        if name:
            bag["Name"] = name
    STATE.save()
    reply = ok(mTrial=name, mTrialInstance=ident, mOptedIn=True, removeslotcooldowns=False)
    if name:
        reply[name] = True
    return reply


@route("game", "trialsscreenvisits")
def trials_screen_visits(req, method, parts, body, query):
    return _trial_report()


@route("game", "calltoactionclicks")
def call_to_action_clicks(req, method, parts, body, query):
    # Telemetry: which call-to-action button the player pressed. Nothing to answer.
    return ok()


@route("game", "triads")
def triads_other(req, method, parts, body, query):
    # Player-run triads (clans) need other players; report none available.
    return ok(mTriads=[], mTriadMembers=[], mTriadInvites=[])


# ---- commerce / messaging / accounts ---------------------------------------------
@route("commerce", "storelink")
def store_link(req, method, parts, body, query):
    return ok(mStoreURL="")


@route("messaging", "channel/notices")
def notices(req, method, parts, body, query):
    # channel/notices/<n>: the client's global-notice channel. Keys come from the
    # callback's reflection dump; mBroadcastMessage/mBroadcastMessageType are the
    # wrapper keys the exe's MessagingService reads around the same callback.
    items = world.WORLD.notices()
    return ok(mBroadcastMessage=items, mBroadcastMessageType=1, mNotices=items)


@route("social", "messaging")
def private_messages(req, method, parts, body, query):
    # social/messaging: the client's message cache. v1 keeps messages server-side;
    # the friends-list chat box reads them back through messaging/private.
    key = _mp_req_account(req)
    if key is None:
        return ok()
    return ok(mMessages=world.WORLD.inbox_rows(key))


@route("messaging", "private")
def private_message_send(req, method, parts, body, query):
    """messaging/private/<to account id>: send (POST) or read a conversation (GET).

    The exe sends {"mToAccountID", "mFromAccountID", "mDateUTC"} plus the text;
    the exact text key is not in the dump, so every plausible key is accepted.
    """
    key = _mp_req_account(req)
    if key is None:
        return ok()
    other = world.WORLD.key_by_account_id(parts[1]) if len(parts) > 1 else None
    if method == "GET":
        return ok(mMessages=world.WORLD.conversation_rows(key, other))
    data = _json(body)
    to = str(data.get("mToAccountID") or (parts[1] if len(parts) > 1 else ""))
    text = (data.get("mMessageText") or data.get("mText") or data.get("mBody")
            or data.get("text") or data.get("message") or "")
    recipient = world.WORLD.key_by_account_id(to) or world.WORLD.find_by_name(to)
    if recipient:
        world.WORLD.send_message(key, recipient, str(text)[:512])
    return ok()


def _account_info(req, method, parts, body, query):
    return ok(AvatarUrl="", SEAvatarUrl="", FacebookLinked=False, FacebookAvatarUrl="",
              FacebookLink="", SteamLinked=False, SteamAvatarUrl="", SteamLink="",
              GravatarUrl="", GravatarLink="", Email="")


def _twitter_status(req, method, parts, body, query):
    return ok(mText="", mStatusUrl="", mTwitterUrl="", mUserName="", mTwitterUserName="",
              mProfileImageUrl="")


def _friend_referral(req, method, parts, body, query):
    return ok(data={"URL": ""})


for _service in ("login", "accounts", "social"):
    route(_service, "accountinfo")(_account_info)
    route(_service, "updateavatar")(_account_info)
    route(_service, "twitterstatus")(_twitter_status)
    route(_service, "friendreferral")(_friend_referral)
