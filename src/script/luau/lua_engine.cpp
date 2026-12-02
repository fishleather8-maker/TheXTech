#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <memory>
#include <type_traits>

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <Utils/files.h>
#include <Logger/logger.h>
#include <fmt_format_ne.h>

#include "global_constants.h"
#include "globals.h"
#include "global_dirs.h"
#include "npc.h"
#include "npc_id.h"
#include "npc_traits.h"
#include "npc/npc_queues.h"
#include "player.h"
#include "blocks.h"
#include "effect.h"
#include "eff_id.h"
#include "sound.h"
#include "graphics.h"
#include "core/render.h"
#include "main/trees.h"
#include "location.h"

#include "script/luau/lua_engine.h"

namespace
{

constexpr int XTECH_NOREF = -1;
int s_nextRefId = 0;

static int refMake(lua_State* L)
{
    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechRefs");
    if(lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "_XTechRefs");
    }
    int id = ++s_nextRefId;
    lua_pushvalue(L, -2);
    lua_rawseti(L, -2, id);
    lua_pop(L, 2);
    return id;
}

static void refGet(lua_State* L, int id)
{
    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechRefs");
    if(lua_istable(L, -1))
        lua_rawgeti(L, -1, id);
    else
        lua_pushnil(L);
    lua_remove(L, -2);
}

static void refFree(lua_State* L, int& id)
{
    if(id == XTECH_NOREF) return;
    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechRefs");
    if(lua_istable(L, -1))
    {
        lua_pushnil(L);
        lua_rawseti(L, -2, id);
    }
    lua_pop(L, 1);
    id = XTECH_NOREF;
}

struct NpcCallbacks
{
    int onInit = XTECH_NOREF;
    int onTick = XTECH_NOREF;
    int onTouch = XTECH_NOREF;
    int onHarm = XTECH_NOREF;
    int onKill = XTECH_NOREF;
};

lua_State* s_L = nullptr;
bool s_loaded = false;
std::string s_lastError;
int s_errorTimer = 0;
std::string s_statusMsg;
int s_statusTimer = 0;

constexpr int MAX_PLR_SLOTS = 16;
std::string s_customPowerup[MAX_PLR_SLOTS];
bool s_hideSprite[MAX_PLR_SLOTS] = {};
int s_plrDataRef[MAX_PLR_SLOTS];

int s_npcDataRef[maxNPCs + 1];
bool s_npcInited[maxNPCs + 1] = {};
int s_npcLastType[maxNPCs + 1] = {};

std::unordered_map<int, NpcCallbacks> s_npcCallbacks;
std::vector<std::unique_ptr<StdPicture>> s_images;

static void* l_alloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
    (void)ud;
    (void)osize;
    if(nsize == 0)
    {
        free(ptr);
        return nullptr;
    }
    return realloc(ptr, nsize);
}

static void reportError(lua_State* L, const char* where)
{
    const char* msg = lua_tostring(L, -1);
    std::string err = fmt::sprintf_ne("[%s] %s", where, msg ? msg : "unknown error");
    pLogWarning("%s", err.c_str());
    s_lastError = err;
    s_errorTimer = 300;
    lua_pop(L, 1);
}

static inline void regFn(lua_State* L, const char* name, lua_CFunction fn)
{
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, -2, name);
}

static inline double numToD(num_t n)
{
#ifdef THEXTECH_FIXED_POINT
    return (double)n;
#else
    return (double)n;
#endif
}

static inline num_t dToNum(double d)
{
#ifdef THEXTECH_FIXED_POINT
    return num_t(d, nullptr);
#else
    return (num_t)d;
#endif
}

static inline numf_t dToNumf(double d)
{
#ifdef THEXTECH_FIXED_POINT
    return numf_t(d, nullptr);
#else
    return (numf_t)d;
#endif
}

static XTColor parseColor(lua_State* L, int argIdx, XTColor defCol = XTColor(255, 255, 255, 255))
{
    if(lua_gettop(L) < argIdx || lua_isnil(L, argIdx))
        return defCol;
    uint32_t c = (uint32_t)lua_tonumber(L, argIdx);
    if(c <= 0xFFFFFFu)
        return XTColor((uint8_t)((c >> 16) & 0xFF), (uint8_t)((c >> 8) & 0xFF), (uint8_t)(c & 0xFF), 255);
    return XTColor((uint8_t)((c >> 24) & 0xFF), (uint8_t)((c >> 16) & 0xFF), (uint8_t)((c >> 8) & 0xFF), (uint8_t)(c & 0xFF));
}

static std::string resolveScriptPath(const std::string& name, bool checkGlobalAssets = false)
{
    std::string p = g_dirCustom.resolveFileCaseExistsAbs(name);
    if(p.empty()) p = g_dirCustom.resolveFileCaseExistsAbs("scripts/" + name);
    if(p.empty()) p = g_dirEpisode.resolveFileCaseExistsAbs(name);
    if(p.empty()) p = g_dirEpisode.resolveFileCaseExistsAbs("scripts/" + name);
    if(p.empty() && checkGlobalAssets)
    {
        std::string g1 = AppPath + "graphics/npc/" + name;
        if(Files::fileExists(g1)) return g1;
        std::string g2 = AppPath + "scripts/" + name;
        if(Files::fileExists(g2)) return g2;
        std::string g3 = AppPath + name;
        if(Files::fileExists(g3)) return g3;
    }
    return p;
}

static bool compileAndPushChunk(lua_State* L, const std::string& path, const char* chunkName)
{
    Files::Data d = Files::load_file(path);
    if(d.empty())
        return false;
    size_t bcSize = 0;
    char* bc = luau_compile(d.c_str(), d.size(), nullptr, &bcSize);
    if(!bc)
        return false;
    int res = luau_load(L, chunkName, bc, bcSize, 0);
    free(bc);
    if(res != 0)
    {
        reportError(L, chunkName);
        return false;
    }
    return true;
}

// ---- Userdata wrappers ----
struct PlrHandle { int idx; };
struct NpcHandle { int idx; };
struct BlkHandle { int idx; };

static void pushPlayer(lua_State* L, int idx)
{
    if(idx < 1 || idx > numPlayers) { lua_pushnil(L); return; }
    PlrHandle* u = (PlrHandle*)lua_newuserdata(L, sizeof(PlrHandle));
    u->idx = idx;
    luaL_getmetatable(L, "XTechPlayer");
    lua_setmetatable(L, -2);
}

static void pushNPC(lua_State* L, int idx)
{
    if(idx < 1 || idx > numNPCs) { lua_pushnil(L); return; }
    NpcHandle* u = (NpcHandle*)lua_newuserdata(L, sizeof(NpcHandle));
    u->idx = idx;
    luaL_getmetatable(L, "XTechNPC");
    lua_setmetatable(L, -2);
}

static void pushBlock(lua_State* L, int idx)
{
    if(idx < 1 || idx > numBlock) { lua_pushnil(L); return; }
    BlkHandle* u = (BlkHandle*)lua_newuserdata(L, sizeof(BlkHandle));
    u->idx = idx;
    luaL_getmetatable(L, "XTechBlock");
    lua_setmetatable(L, -2);
}

// ---- Player methods & fields ----
static int l_plr_harm(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx >= 1 && u->idx <= numPlayers)
        PlayerHurt(u->idx);
    return 0;
}

static int l_plr_kill(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx >= 1 && u->idx <= numPlayers)
        PlayerDead(u->idx);
    return 0;
}

static int l_plr_isOnGround(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushboolean(L, 0); return 1; }
    const auto& p = Player[u->idx];
    bool ground = (p.StandingOnNPC != 0 || p.Slope != 0 || (numToD(p.Location.SpeedY) == 0.0 && p.Jump == 0));
    lua_pushboolean(L, ground ? 1 : 0);
    return 1;
}

static int l_plr_index(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "harm") == 0) { lua_pushcfunction(L, l_plr_harm, "harm"); return 1; }
    if(strcmp(k, "kill") == 0) { lua_pushcfunction(L, l_plr_kill, "kill"); return 1; }
    if(strcmp(k, "isOnGround") == 0) { lua_pushcfunction(L, l_plr_isOnGround, "isOnGround"); return 1; }
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushnil(L); return 1; }
    const auto& p = Player[u->idx];
    int slot = (u->idx < MAX_PLR_SLOTS) ? u->idx : 0;

    if(strcmp(k, "idx") == 0) lua_pushinteger(L, u->idx);
    else if(strcmp(k, "x") == 0) lua_pushnumber(L, numToD(p.Location.X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, numToD(p.Location.Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(p.Location.Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(p.Location.Height));
    else if(strcmp(k, "speedX") == 0) lua_pushnumber(L, numToD(p.Location.SpeedX));
    else if(strcmp(k, "speedY") == 0) lua_pushnumber(L, numToD(p.Location.SpeedY));
    else if(strcmp(k, "direction") == 0) lua_pushinteger(L, (int)p.Direction);
    else if(strcmp(k, "powerup") == 0) lua_pushinteger(L, (int)p.State);
    else if(strcmp(k, "character") == 0) lua_pushinteger(L, (int)p.Character);
    else if(strcmp(k, "mount") == 0) lua_pushinteger(L, (int)p.Mount);
    else if(strcmp(k, "mountType") == 0) lua_pushinteger(L, (int)p.MountType);
    else if(strcmp(k, "frame") == 0) lua_pushinteger(L, (int)p.Frame);
    else if(strcmp(k, "immune") == 0) lua_pushinteger(L, (int)p.Immune);
    else if(strcmp(k, "invincibility") == 0) lua_pushinteger(L, (int)p.InvincibilityTime);
    else if(strcmp(k, "dead") == 0) lua_pushboolean(L, p.Dead);
    else if(strcmp(k, "ducking") == 0) lua_pushboolean(L, p.Duck);
    else if(strcmp(k, "rolling") == 0) lua_pushboolean(L, p.Rolling);
    else if(strcmp(k, "holdingNPC") == 0) lua_pushinteger(L, (int)p.HoldingNPC);
    else if(strcmp(k, "heldBonus") == 0) lua_pushinteger(L, (int)p.HeldBonus);
    else if(strcmp(k, "section") == 0) lua_pushinteger(L, (int)p.Section);
    else if(strcmp(k, "standingOnNPC") == 0) lua_pushinteger(L, (int)p.StandingOnNPC);
    else if(strcmp(k, "slope") == 0) lua_pushinteger(L, (int)p.Slope);
    else if(strcmp(k, "customPowerup") == 0) lua_pushstring(L, s_customPowerup[slot].c_str());
    else if(strcmp(k, "hideSprite") == 0) lua_pushboolean(L, s_hideSprite[slot]);
    else if(strcmp(k, "data") == 0)
    {
        if(s_plrDataRef[slot] == XTECH_NOREF)
        {
            lua_newtable(L);
            lua_pushvalue(L, -1);
            s_plrDataRef[slot] = refMake(L);
        }
        else
            refGet(L, s_plrDataRef[slot]);
    }
    else if(strcmp(k, "keys") == 0)
    {
        lua_newtable(L);
        lua_pushboolean(L, p.Controls.Left); lua_setfield(L, -2, "left");
        lua_pushboolean(L, p.Controls.Right); lua_setfield(L, -2, "right");
        lua_pushboolean(L, p.Controls.Up); lua_setfield(L, -2, "up");
        lua_pushboolean(L, p.Controls.Down); lua_setfield(L, -2, "down");
        lua_pushboolean(L, p.Controls.Jump); lua_setfield(L, -2, "jump");
        lua_pushboolean(L, p.Controls.AltJump); lua_setfield(L, -2, "altJump");
        lua_pushboolean(L, p.Controls.Run); lua_setfield(L, -2, "run");
        lua_pushboolean(L, p.Controls.AltRun); lua_setfield(L, -2, "altRun");
        lua_pushboolean(L, p.Controls.Drop); lua_setfield(L, -2, "drop");
        lua_pushboolean(L, p.Controls.Start); lua_setfield(L, -2, "start");
    }
    else
        lua_pushnil(L);
    return 1;
}

static int l_plr_newindex(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx < 1 || u->idx > numPlayers) return 0;
    const char* k = luaL_checkstring(L, 2);
    auto& p = Player[u->idx];
    int slot = (u->idx < MAX_PLR_SLOTS) ? u->idx : 0;

    if(strcmp(k, "x") == 0) p.Location.X = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "y") == 0) p.Location.Y = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "width") == 0) p.Location.Width = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "height") == 0) p.Location.Height = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "speedX") == 0) p.Location.SpeedX = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "speedY") == 0) p.Location.SpeedY = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "direction") == 0) p.Direction = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "powerup") == 0) p.State = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "character") == 0) p.Character = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "mount") == 0) p.Mount = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "mountType") == 0) p.MountType = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frame") == 0) p.Frame = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "immune") == 0) p.Immune = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "invincibility") == 0) p.InvincibilityTime = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "ducking") == 0) p.Duck = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "rolling") == 0) p.Rolling = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "heldBonus") == 0) p.HeldBonus = NPCID((int)lua_tointeger(L, 3));
    else if(strcmp(k, "customPowerup") == 0)
    {
        const char* s = lua_tostring(L, 3);
        s_customPowerup[slot] = s ? s : "";
    }
    else if(strcmp(k, "hideSprite") == 0) s_hideSprite[slot] = lua_toboolean(L, 3) != 0;
    return 0;
}

// ---- NPC methods & fields ----
static int l_npc_kill(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int reason = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 9;
    if(u->idx >= 1 && u->idx <= numNPCs)
    {
        NPC[u->idx].Killed = (vbint_t)reason;
        NPCQueues::Killed.push_back(u->idx);
    }
    return 0;
}

static int l_npc_harm(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int reason = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 3;
    int culprit = (lua_gettop(L) >= 3 && !lua_isnil(L, 3)) ? (int)lua_tointeger(L, 3) : 1;
    if(u->idx >= 1 && u->idx <= numNPCs)
        NPCHit(u->idx, reason, culprit);
    return 0;
}

static bool aabbOverlap(const Location_t& a, const Location_t& b)
{
    return numToD(a.X) < numToD(b.X) + numToD(b.Width) &&
           numToD(a.X) + numToD(a.Width) > numToD(b.X) &&
           numToD(a.Y) < numToD(b.Y) + numToD(b.Height) &&
           numToD(a.Y) + numToD(a.Height) > numToD(b.Y);
}

static int l_npc_collidesWith(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    if(u->idx < 1 || u->idx > numNPCs) { lua_pushboolean(L, 0); return 1; }
    const Location_t& a = NPC[u->idx].Location;
    if(lua_isuserdata(L, 2))
    {
        if(lua_getmetatable(L, 2))
        {
            luaL_getmetatable(L, "XTechPlayer");
            bool isPlr = lua_rawequal(L, -1, -2) != 0;
            lua_pop(L, 1);
            if(isPlr)
            {
                lua_pop(L, 1);
                PlrHandle* p = (PlrHandle*)lua_touserdata(L, 2);
                if(p && p->idx >= 1 && p->idx <= numPlayers)
                {
                    lua_pushboolean(L, aabbOverlap(a, Player[p->idx].Location));
                    return 1;
                }
            }
            else
            {
                luaL_getmetatable(L, "XTechNPC");
                bool isNpc = lua_rawequal(L, -1, -2) != 0;
                lua_pop(L, 2);
                if(isNpc)
                {
                    NpcHandle* n2 = (NpcHandle*)lua_touserdata(L, 2);
                    if(n2 && n2->idx >= 1 && n2->idx <= numNPCs)
                    {
                        lua_pushboolean(L, aabbOverlap(a, NPC[n2->idx].Location));
                        return 1;
                    }
                }
            }
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

static int l_npc_index(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "kill") == 0) { lua_pushcfunction(L, l_npc_kill, "kill"); return 1; }
    if(strcmp(k, "harm") == 0) { lua_pushcfunction(L, l_npc_harm, "harm"); return 1; }
    if(strcmp(k, "collidesWith") == 0) { lua_pushcfunction(L, l_npc_collidesWith, "collidesWith"); return 1; }

    bool valid = (u->idx >= 1 && u->idx <= numNPCs && NPC[u->idx].Killed == 0);
    if(strcmp(k, "isValid") == 0) { lua_pushboolean(L, valid); return 1; }
    if(u->idx < 1 || u->idx > numNPCs) { lua_pushnil(L); return 1; }
    const auto& n = NPC[u->idx];

    if(strcmp(k, "idx") == 0) lua_pushinteger(L, u->idx);
    else if(strcmp(k, "id") == 0) lua_pushinteger(L, (int)n.Type);
    else if(strcmp(k, "x") == 0) lua_pushnumber(L, numToD(n.Location.X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, numToD(n.Location.Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(n.Location.Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(n.Location.Height));
    else if(strcmp(k, "speedX") == 0) lua_pushnumber(L, numToD(n.Location.SpeedX));
    else if(strcmp(k, "speedY") == 0) lua_pushnumber(L, numToD(n.Location.SpeedY));
    else if(strcmp(k, "direction") == 0) lua_pushinteger(L, (int)n.Direction);
    else if(strcmp(k, "frame") == 0) lua_pushinteger(L, (int)n.Frame);
    else if(strcmp(k, "frameCount") == 0) lua_pushinteger(L, (int)n.FrameCount);
    else if(strcmp(k, "active") == 0) lua_pushboolean(L, n.Active);
    else if(strcmp(k, "hidden") == 0) lua_pushboolean(L, n.Hidden);
    else if(strcmp(k, "friendly") == 0 || strcmp(k, "inert") == 0) lua_pushboolean(L, n.Inert);
    else if(strcmp(k, "killed") == 0) lua_pushinteger(L, (int)n.Killed);
    else if(strcmp(k, "projectile") == 0) lua_pushboolean(L, n.Projectile);
    else if(strcmp(k, "special") == 0) lua_pushinteger(L, (int)n.Special);
    else if(strcmp(k, "special2") == 0) lua_pushinteger(L, (int)n.Special2);
    else if(strcmp(k, "section") == 0) lua_pushinteger(L, (int)n.Section);
    else if(strcmp(k, "variant") == 0) lua_pushinteger(L, (int)n.Variant);
    else if(strcmp(k, "holdingPlayer") == 0) lua_pushinteger(L, (int)n.HoldingPlayer);
    else if(strcmp(k, "data") == 0)
    {
        if(s_npcDataRef[u->idx] == XTECH_NOREF)
        {
            lua_newtable(L);
            lua_pushvalue(L, -1);
            s_npcDataRef[u->idx] = refMake(L);
        }
        else
            refGet(L, s_npcDataRef[u->idx]);
    }
    else
        lua_pushnil(L);
    return 1;
}

static int l_npc_newindex(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    if(u->idx < 1 || u->idx > numNPCs) return 0;
    const char* k = luaL_checkstring(L, 2);
    auto& n = NPC[u->idx];

    if(strcmp(k, "id") == 0) n.Type = NPCID((int)lua_tointeger(L, 3));
    else if(strcmp(k, "x") == 0) n.Location.X = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "y") == 0) n.Location.Y = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "width") == 0) n.Location.Width = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "height") == 0) n.Location.Height = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "speedX") == 0) n.Location.SpeedX = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "speedY") == 0) n.Location.SpeedY = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "direction") == 0) n.Direction = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frame") == 0) n.Frame = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frameCount") == 0) n.FrameCount = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "active") == 0) n.Active = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "hidden") == 0) n.Hidden = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "friendly") == 0 || strcmp(k, "inert") == 0) n.Inert = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "projectile") == 0) n.Projectile = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "special") == 0) n.Special = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "special2") == 0) n.Special2 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "variant") == 0) n.Variant = (uint8_t)lua_tointeger(L, 3);
    else if(strcmp(k, "cantHurt") == 0) n.CantHurt = (vbint_t)lua_tointeger(L, 3);
    return 0;
}

// ---- Block methods & fields ----
static int l_blk_hit(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    int idx = u->idx;
    if(idx < 1 || idx > numBlock) return 0;
    bool fromTop = (lua_gettop(L) >= 2) ? (lua_toboolean(L, 2) != 0) : false;
    int plrIdx = (lua_gettop(L) >= 3) ? (int)lua_tointeger(L, 3) : 1;
    (void)fromTop; (void)plrIdx;
    BlockHit(idx);
    return 0;
}

static int l_blk_remove(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    int idx = u->idx;
    if(idx < 1 || idx > numBlock) return 0;
    bool effect = (lua_gettop(L) >= 2) ? (lua_toboolean(L, 2) != 0) : true;
    if(effect)
        NewEffect(EFFID_SMOKE_S5, Block[idx].Location);
    
    return 0;
}

static int l_blk_index(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "hit") == 0) { lua_pushcfunction(L, l_blk_hit, "hit"); return 1; }
    if(strcmp(k, "remove") == 0) { lua_pushcfunction(L, l_blk_remove, "remove"); return 1; }
    bool valid = (u->idx >= 1 && u->idx <= numBlock && !Block[u->idx].Hidden);
    if(strcmp(k, "isValid") == 0) { lua_pushboolean(L, valid); return 1; }
    if(u->idx < 1 || u->idx > numBlock) { lua_pushnil(L); return 1; }
    const auto& b = Block[u->idx];
    if(strcmp(k, "idx") == 0) lua_pushinteger(L, u->idx);
    else if(strcmp(k, "id") == 0) lua_pushinteger(L, (int)b.Type);
    else if(strcmp(k, "x") == 0) lua_pushnumber(L, numToD(b.Location.X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, numToD(b.Location.Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(b.Location.Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(b.Location.Height));
    else if(strcmp(k, "hidden") == 0) lua_pushboolean(L, b.Hidden);
    else lua_pushnil(L);
    return 1;
}

// ---- Namespaces ----
static int l_Player_call(lua_State* L)
{
    int idx = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 1;
    pushPlayer(L, idx);
    return 1;
}

static int l_Player_get(lua_State* L)
{
    if(lua_gettop(L) >= 1 && !lua_isnil(L, 1))
    {
        pushPlayer(L, (int)lua_tointeger(L, 1));
        return 1;
    }
    lua_newtable(L);
    for(int i = 1; i <= numPlayers; ++i)
    {
        pushPlayer(L, i);
        lua_rawseti(L, -2, i);
    }
    return 1;
}

static int l_NPC_spawn(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    double x = luaL_checknumber(L, 2);
    double y = luaL_checknumber(L, 3);
    int sec = (lua_gettop(L) >= 4 && !lua_isnil(L, 4)) ? (int)lua_tointeger(L, 4) : (numPlayers >= 1 ? (int)Player[1].Section : 0);
    int dir = (lua_gettop(L) >= 5 && !lua_isnil(L, 5)) ? (int)lua_tointeger(L, 5) : -1;

    if(id < 1 || id > maxNPCType || numNPCs >= maxNPCs - 105)
    {
        lua_pushnil(L);
        return 1;
    }

    numNPCs++;
    int idx = numNPCs;
    NPC[idx] = NPC_t();
    auto& n = NPC[idx];
    n.Type = NPCID(id);
    n.DefaultType = n.Type;
    n.Location.X = dToNum(x);
    n.Location.Y = dToNum(y);
    n.Location.Width = (num_t)NPCTraits[id].TWidth;
    n.Location.Height = (num_t)NPCTraits[id].THeight;
    n.DefaultLocationX = n.Location.X;
    n.DefaultLocationY = n.Location.Y;
    n.Section = (uint8_t)sec;
    n.Direction = (vbint_t)dir;
    n.Active = true;
    n.TimeLeft = 100;
    CheckSectionNPC(idx);
    treeNPCAdd(numNPCs);
    NPCQueues::update(idx);

    refFree(L, s_npcDataRef[idx]);
    s_npcInited[idx] = false;
    s_npcLastType[idx] = id;

    pushNPC(L, idx);
    return 1;
}

static int l_NPC_get(lua_State* L)
{
    int filterId = (lua_gettop(L) >= 1 && lua_isnumber(L, 1)) ? (int)lua_tointeger(L, 1) : 0;
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numNPCs; ++i)
    {
        if(NPC[i].Killed != 0 || NPC[i].Hidden)
            continue;
        if(filterId == 0 || (int)NPC[i].Type == filterId)
        {
            pushNPC(L, i);
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static int l_NPC_getIntersecting(lua_State* L)
{
    double x1 = luaL_checknumber(L, 1);
    double y1 = luaL_checknumber(L, 2);
    double x2 = luaL_checknumber(L, 3);
    double y2 = luaL_checknumber(L, 4);
    Location_t box;
    box.X = dToNum(x1); box.Y = dToNum(y1);
    box.Width = dToNum(x2 - x1); box.Height = dToNum(y2 - y1);
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numNPCs; ++i)
    {
        if(NPC[i].Killed != 0 || NPC[i].Hidden)
            continue;
        if(aabbOverlap(box, NPC[i].Location))
        {
            pushNPC(L, i);
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static void registerNpcTable(lua_State* L, int id, int tblIdx)
{
    if(tblIdx < 0) tblIdx = lua_gettop(L) + 1 + tblIdx;
    NpcCallbacks& cb = s_npcCallbacks[id];
    auto unrefIf = [&](int& ref) { refFree(L, ref); };
    unrefIf(cb.onInit); unrefIf(cb.onTick); unrefIf(cb.onTouch); unrefIf(cb.onHarm); unrefIf(cb.onKill);

    auto grab = [&](const char* f1, const char* f2, int& outRef) {
        lua_getfield(L, tblIdx, f1);
        if(!lua_isfunction(L, -1) && f2)
        {
            lua_pop(L, 1);
            lua_getfield(L, tblIdx, f2);
        }
        if(lua_isfunction(L, -1))
            outRef = refMake(L);
        else
            lua_pop(L, 1);
    };
    grab("onInit", "onInitNPC", cb.onInit);
    grab("onTick", "onTickNPC", cb.onTick);
    grab("onTouch", "onTouchNPC", cb.onTouch);
    grab("onHarm", "onHarmNPC", cb.onHarm);
    grab("onKill", "onKillNPC", cb.onKill);
}

static int l_NPC_register(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    registerNpcTable(L, id, 2);
    return 0;
}

static int l_NPC_config(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    if(id < 1 || id > maxNPCType) return 0;
    auto& t = NPCTraits[id];

    auto getInt = [&](const char* k, auto& dst) {
        lua_getfield(L, 2, k);
        if(lua_isnumber(L, -1)) dst = static_cast<std::decay_t<decltype(dst)>>(lua_tointeger(L, -1));
        lua_pop(L, 1);
    };
    auto getBool = [&](const char* k, auto dstSetter) {
        lua_getfield(L, 2, k);
        if(!lua_isnil(L, -1)) dstSetter(lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
    };

    getInt("width", t.TWidth);
    getInt("height", t.THeight);
    getInt("gfxwidth", t.WidthGFX);
    getInt("gfxheight", t.HeightGFX);
    getInt("gfxoffsetx", t.FrameOffsetX);
    getInt("gfxoffsety", t.FrameOffsetY);
    getInt("frames", t.TFrames);
    getInt("framespeed", t.FrameSpeed);
    getInt("framestyle", t.FrameStyle);
    getInt("score", t.Score);
    lua_getfield(L, 2, "speedvar");
    if(lua_isnumber(L, -1)) t.Speedvar = dToNumf(lua_tonumber(L, -1));
    lua_pop(L, 1);

    getBool("nogravity", [&](bool v){ t.NoGravity = v; });
    getBool("noblockcollision", [&](bool v){ t.NoClipping = v; });
    getBool("noclipping", [&](bool v){ t.NoClipping = v; });
    getBool("jumphurt", [&](bool v){ t.JumpHurt = v; });
    getBool("wonthurt", [&](bool v){ t.WontHurt = v; });
    getBool("isbonus", [&](bool v){ t.IsABonus = v; });
    getBool("nofireball", [&](bool v){ t.NoFireBall = v; });
    getBool("noiceball", [&](bool v){ t.NoIceBall = v; });
    getBool("foreground", [&](bool v){ t.Foreground = v; });
    getBool("canwalkon", [&](bool v){ t.CanWalkOn = v; });
    getBool("movesplayer", [&](bool v){ t.MovesPlayer = v; });
    getBool("grabbable", [&](bool v){ t.IsGrabbable = v; });
    getBool("turnsatcliffs", [&](bool v){ t.TurnsAtCliffs = v; });
    return 0;
}

static int l_Block_get(lua_State* L)
{
    int filterId = (lua_gettop(L) >= 1 && lua_isnumber(L, 1)) ? (int)lua_tointeger(L, 1) : 0;
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden) continue;
        if(filterId == 0 || (int)Block[i].Type == filterId)
        {
            pushBlock(L, i);
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static int l_Block_getIntersecting(lua_State* L)
{
    double x1 = luaL_checknumber(L, 1);
    double y1 = luaL_checknumber(L, 2);
    double x2 = luaL_checknumber(L, 3);
    double y2 = luaL_checknumber(L, 4);
    Location_t box;
    box.X = dToNum(x1); box.Y = dToNum(y1);
    box.Width = dToNum(x2 - x1); box.Height = dToNum(y2 - y1);
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden) continue;
        if(aabbOverlap(box, Block[i].Location))
        {
            pushBlock(L, i);
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static int l_Text_print(lua_State* L)
{
    const char* txt = luaL_checkstring(L, 1);
    int x = (int)luaL_checknumber(L, 2);
    int y = (int)luaL_checknumber(L, 3);
    int font = (lua_gettop(L) >= 4 && !lua_isnil(L, 4)) ? (int)lua_tointeger(L, 4) : 4;
    XTColor col = parseColor(L, 5);
    SuperPrint(std::string(txt), font, x, y, col);
    return 0;
}

static int l_Graphics_loadImage(lua_State* L)
{
    const char* name = luaL_checkstring(L, 1);
    std::string p = resolveScriptPath(name);
    if(p.empty())
    {
        pLogWarning("[Lua] Image not found: %s", name);
        lua_pushinteger(L, 0);
        return 1;
    }
    s_images.push_back(std::make_unique<StdPicture>());
    XRender::lazyLoadPicture(*s_images.back(), p);
    lua_pushinteger(L, (lua_Integer)s_images.size());
    return 1;
}

static int l_Graphics_getImageSize(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    if(id < 1 || id > (int)s_images.size()) { lua_pushinteger(L, 0); lua_pushinteger(L, 0); return 2; }
    lua_pushinteger(L, s_images[id - 1]->w);
    lua_pushinteger(L, s_images[id - 1]->h);
    return 2;
}

static void drawImageCommon(lua_State* L, bool sceneCoords)
{
    int id = (int)luaL_checkinteger(L, 1);
    if(id < 1 || id > (int)s_images.size()) return;
    StdPicture& pic = *s_images[id - 1];
    if(!pic.inited) return;

    double x = luaL_checknumber(L, 2);
    double y = luaL_checknumber(L, 3);
    int sx = (lua_gettop(L) >= 4 && !lua_isnil(L, 4)) ? (int)lua_tonumber(L, 4) : 0;
    int sy = (lua_gettop(L) >= 5 && !lua_isnil(L, 5)) ? (int)lua_tonumber(L, 5) : 0;
    int w  = (lua_gettop(L) >= 6 && !lua_isnil(L, 6)) ? (int)lua_tonumber(L, 6) : pic.w;
    int h  = (lua_gettop(L) >= 7 && !lua_isnil(L, 7)) ? (int)lua_tonumber(L, 7) : pic.h;
    double alpha = (lua_gettop(L) >= 8 && !lua_isnil(L, 8)) ? lua_tonumber(L, 8) : 1.0;

    int dx = (int)x;
    int dy = (int)y;
    if(sceneCoords)
    {
        dx = num_t::floor(vScreen[1].CameraAddX() + dToNum(x));
        dy = num_t::floor(vScreen[1].CameraAddY() + dToNum(y));
    }
    uint8_t a = (uint8_t)std::max(0, std::min(255, (int)(alpha * 255.0)));
    XRender::renderTextureBasic(dx, dy, w, h, pic, sx, sy, XTColor(255, 255, 255, a));
}

static int l_Graphics_drawImage(lua_State* L)
{
    bool scene = (lua_gettop(L) >= 9) ? (lua_toboolean(L, 9) != 0) : false;
    drawImageCommon(L, scene);
    return 0;
}

static int l_Graphics_drawImageToScene(lua_State* L)
{
    drawImageCommon(L, true);
    return 0;
}

static int l_Graphics_drawBox(lua_State* L)
{
    double x = luaL_checknumber(L, 1);
    double y = luaL_checknumber(L, 2);
    int w = (int)luaL_checknumber(L, 3);
    int h = (int)luaL_checknumber(L, 4);
    XTColor col = parseColor(L, 5, XTColor(0, 0, 0, 180));
    bool filled = (lua_gettop(L) >= 6 && !lua_isnil(L, 6)) ? (lua_toboolean(L, 6) != 0) : true;
    bool scene = (lua_gettop(L) >= 7 && !lua_isnil(L, 7)) ? (lua_toboolean(L, 7) != 0) : false;
    int dx = (int)x;
    int dy = (int)y;
    if(scene)
    {
        dx = num_t::floor(vScreen[1].CameraAddX() + dToNum(x));
        dy = num_t::floor(vScreen[1].CameraAddY() + dToNum(y));
    }
    XRender::renderRect(dx, dy, w, h, col, filled);
    return 0;
}

static int l_SFX_play(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    int loops = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 0;
    int vol = (lua_gettop(L) >= 3 && !lua_isnil(L, 3)) ? (int)lua_tointeger(L, 3) : 128;
    PlaySound(id, loops, vol);
    return 0;
}

static int l_Effect_spawn(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    double x = luaL_checknumber(L, 2);
    double y = luaL_checknumber(L, 3);
    Location_t loc; loc.X = dToNum(x); loc.Y = dToNum(y);
    NewEffect(static_cast<decltype(EFFID_SMOKE_S5)>(id), loc);
    return 0;
}

static int l_Misc_log(lua_State* L)
{
    const char* s = luaL_checkstring(L, 1);
    pLogDebug("[Lua] %s", s);
    return 0;
}

static int l_Camera_get(lua_State* L)
{
    lua_newtable(L);
    lua_pushnumber(L, -numToD(vScreen[1].X)); lua_setfield(L, -2, "x");
    lua_pushnumber(L, -numToD(vScreen[1].Y)); lua_setfield(L, -2, "y");
    lua_pushnumber(L, numToD(vScreen[1].Width)); lua_setfield(L, -2, "width");
    lua_pushnumber(L, numToD(vScreen[1].Height)); lua_setfield(L, -2, "height");
    return 1;
}

static void registerAPI(lua_State* L)
{
    // XTechPlayer metatable
    luaL_newmetatable(L, "XTechPlayer");
    regFn(L, "__index", l_plr_index);
    regFn(L, "__newindex", l_plr_newindex);
    lua_pop(L, 1);

    // XTechNPC metatable
    luaL_newmetatable(L, "XTechNPC");
    regFn(L, "__index", l_npc_index);
    regFn(L, "__newindex", l_npc_newindex);
    lua_pop(L, 1);

    // XTechBlock metatable
    luaL_newmetatable(L, "XTechBlock");
    regFn(L, "__index", l_blk_index);
    lua_pop(L, 1);

    // Player global (callable table + .get)
    lua_newtable(L);
    regFn(L, "get", l_Player_get);
    lua_newtable(L);
    regFn(L, "__call", l_Player_call);
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Player");

    // Global player shortcut for player 1
    pushPlayer(L, 1);
    lua_setglobal(L, "player");

    // NPC namespace
    lua_newtable(L);
    regFn(L, "spawn", l_NPC_spawn);
    regFn(L, "get", l_NPC_get);
    regFn(L, "getIntersecting", l_NPC_getIntersecting);
    regFn(L, "register", l_NPC_register);
    regFn(L, "config", l_NPC_config);
    lua_setglobal(L, "NPC");

    // Block namespace
    lua_newtable(L);
    regFn(L, "get", l_Block_get);
    regFn(L, "getIntersecting", l_Block_getIntersecting);
    lua_setglobal(L, "Block");

    // Text namespace
    lua_newtable(L);
    regFn(L, "print", l_Text_print);
    lua_setglobal(L, "Text");

    // Graphics namespace
    lua_newtable(L);
    regFn(L, "loadImage", l_Graphics_loadImage);
    regFn(L, "getImageSize", l_Graphics_getImageSize);
    regFn(L, "drawImage", l_Graphics_drawImage);
    regFn(L, "drawImageToScene", l_Graphics_drawImageToScene);
    regFn(L, "drawBox", l_Graphics_drawBox);
    lua_setglobal(L, "Graphics");

    // SFX, Effect, Misc, Camera
    lua_newtable(L); regFn(L, "play", l_SFX_play); lua_setglobal(L, "SFX");
    lua_newtable(L); regFn(L, "spawn", l_Effect_spawn); lua_setglobal(L, "Effect");
    lua_newtable(L); regFn(L, "log", l_Misc_log); lua_setglobal(L, "Misc");
    lua_newtable(L); regFn(L, "get", l_Camera_get); lua_setglobal(L, "Camera");

    // Basic SMBX2 npcManager compatibility shim
    const char* shimCode =
        "npcManager = {}\n"
        "function npcManager.setNpcSettings(t)\n"
        "  if t and t.id then NPC.config(t.id, t) end\n"
        "  return t\n"
        "end\n"
        "function npcManager.registerEvent(id, tbl, evtName, fnName)\n"
        "  if not tbl then return end\n"
        "  local map = {onTick='onTick', onTickEnd='onTick', onDraw='onDraw', onInit='onInit'}\n"
        "  local k = map[evtName] or evtName\n"
        "  local f = fnName and tbl[fnName] or tbl[evtName]\n"
        "  if type(f) == 'function' then\n"
        "    tbl[k] = f\n"
        "    NPC.register(id, tbl)\n"
        "  end\n"
        "end\n";
    size_t sbc = 0;
    char* bc = luau_compile(shimCode, strlen(shimCode), nullptr, &sbc);
    if(bc)
    {
        if(luau_load(L, "npcManager_shim", bc, sbc, 0) == 0)
            lua_pcall(L, 0, 0, 0);
        free(bc);
    }
}

static bool loadNpcScript(lua_State* L, int id)
{
    std::string p = resolveScriptPath(fmt::sprintf_ne("npc-%d.luau", id), true);
    if(p.empty())
        p = resolveScriptPath(fmt::sprintf_ne("npc-%d.lua", id), true);
    if(p.empty())
        return false;

    std::string cname = fmt::sprintf_ne("npc-%d", id);
    if(!compileAndPushChunk(L, p, cname.c_str()))
        return false;

    // Isolated environment inheriting from _G
    lua_newtable(L);
    lua_newtable(L);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1); // keep copy of env
    lua_setfenv(L, -3);   // pops env onto chunk

    // Stack: chunk, env
    lua_pushvalue(L, -2); // push chunk above env
    if(lua_pcall(L, 0, 1, 0) != 0)
    {
        reportError(L, cname.c_str());
        lua_pop(L, 2); // chunk, env
        return false;
    }

    if(lua_istable(L, -1))
        registerNpcTable(L, id, -1);
    else
        registerNpcTable(L, id, -2); // read callbacks from isolated env

    lua_pop(L, 3); // result, env, chunk
    return true;
}

static void callGlobalVoid(const char* name)
{
    if(!s_L) return;
    lua_getglobal(s_L, name);
    if(lua_isfunction(s_L, -1))
    {
        if(lua_pcall(s_L, 0, 0, 0) != 0)
            reportError(s_L, name);
    }
    else
        lua_pop(s_L, 1);
}

} // namespace

namespace LuaEngine
{

void unload()
{
    s_loaded = false;
    s_nextRefId = 0;
    s_npcCallbacks.clear();
    s_images.clear();
    for(int i = 0; i < MAX_PLR_SLOTS; ++i)
        s_plrDataRef[i] = XTECH_NOREF;
    for(int i = 0; i <= maxNPCs; ++i)
    {
        s_npcDataRef[i] = XTECH_NOREF;
        s_npcInited[i] = false;
        s_npcLastType[i] = 0;
    }
    if(s_L)
    {
        lua_close(s_L);
        s_L = nullptr;
    }
}

void onLevelLoad()
{
    unload();
    if(GameMenu || LevelEditor || GameOutro)
        return;

    s_L = lua_newstate(l_alloc, nullptr);
    if(!s_L) return;
    luaL_openlibs(s_L);
    registerAPI(s_L);

    int npcScriptsLoaded = 0;
    for(int id = firstCustomNPCType; id <= 412; ++id)
        if(loadNpcScript(s_L, id)) npcScriptsLoaded++;
    for(int id = 751; id <= maxNPCType; ++id)
        if(loadNpcScript(s_L, id)) npcScriptsLoaded++;

    std::string mainScript = resolveScriptPath("luna.luau", true);
    if(mainScript.empty()) mainScript = resolveScriptPath("luna.lua", true);

    bool lunaLoaded = false;
    if(!mainScript.empty())
    {
        if(compileAndPushChunk(s_L, mainScript, "luna"))
        {
            if(lua_pcall(s_L, 0, 0, 0) != 0)
                reportError(s_L, "luna");
            else
                lunaLoaded = true;
        }
    }

    s_statusMsg = fmt::sprintf_ne("Lua ON | luna:%s | NPCs:%d", lunaLoaded ? "YES" : "NO", npcScriptsLoaded);
    s_statusTimer = 180;
    s_loaded = true;
    callGlobalVoid("onStart");
}

void onTick()
{
    if(GameMenu || LevelEditor || GameOutro)
    {
        if(s_L) unload();
        for(int i = 0; i < MAX_PLR_SLOTS; ++i)
        {
            s_customPowerup[i].clear();
            s_hideSprite[i] = false;
        }
        return;
    }
    if(!s_loaded)
        onLevelLoad();
    if(!s_L) return;

    if(s_errorTimer > 0)
        s_errorTimer--;
    if(s_statusTimer > 0)
        s_statusTimer--;

    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        if(Player[i].Dead)
        {
            s_customPowerup[i].clear();
            s_hideSprite[i] = false;
        }
    }

    callGlobalVoid("onTick");
}

void onDraw()
{
    if(!s_L || GameMenu || LevelEditor || GameOutro)
        return;
    callGlobalVoid("onDraw");
    if(s_statusTimer > 0 && !s_statusMsg.empty())
        SuperPrint(s_statusMsg, 4, 16, 42, XTColor(110, 255, 130, 230));
    if(s_errorTimer > 0 && !s_lastError.empty())
        SuperPrint(s_lastError, 4, 16, 16, XTColor(255, 70, 70, 255));
}

void onTickNPC(int npcIdx)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return;
    int id = (int)NPC[npcIdx].Type;

    if(s_npcLastType[npcIdx] != id)
    {
        refFree(s_L, s_npcDataRef[npcIdx]);
        s_npcInited[npcIdx] = false;
        s_npcLastType[npcIdx] = id;
    }

    auto it = s_npcCallbacks.find(id);
    if(it == s_npcCallbacks.end())
        return;

    if(!s_npcInited[npcIdx])
    {
        s_npcInited[npcIdx] = true;
        if(it->second.onInit != XTECH_NOREF)
        {
            refGet(s_L, it->second.onInit);
            pushNPC(s_L, npcIdx);
            if(lua_pcall(s_L, 1, 0, 0) != 0)
                reportError(s_L, "onInitNPC");
        }
    }

    if(it->second.onTick != XTECH_NOREF)
    {
        refGet(s_L, it->second.onTick);
        pushNPC(s_L, npcIdx);
        if(lua_pcall(s_L, 1, 0, 0) != 0)
            reportError(s_L, "onTickNPC");
    }
}

bool onTouchNPC(int npcIdx, int plrIdx)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return false;
    int id = (int)NPC[npcIdx].Type;
    auto it = s_npcCallbacks.find(id);
    if(it == s_npcCallbacks.end() || it->second.onTouch == XTECH_NOREF)
        return false;

    refGet(s_L, it->second.onTouch);
    pushNPC(s_L, npcIdx);
    pushPlayer(s_L, plrIdx);
    if(lua_pcall(s_L, 2, 1, 0) != 0)
    {
        reportError(s_L, "onTouchNPC");
        return false;
    }
    bool handled = lua_toboolean(s_L, -1) != 0;
    lua_pop(s_L, 1);
    return handled;
}

bool onHarmNPC(int npcIdx, int reason, int culprit)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return false;
    int id = (int)NPC[npcIdx].Type;
    auto it = s_npcCallbacks.find(id);
    if(it == s_npcCallbacks.end() || it->second.onHarm == XTECH_NOREF)
        return false;

    refGet(s_L, it->second.onHarm);
    pushNPC(s_L, npcIdx);
    lua_pushinteger(s_L, reason);
    lua_pushinteger(s_L, culprit);
    if(lua_pcall(s_L, 3, 1, 0) != 0)
    {
        reportError(s_L, "onHarmNPC");
        return false;
    }
    bool cancel = lua_toboolean(s_L, -1) != 0;
    lua_pop(s_L, 1);
    return cancel;
}

void onKillNPC(int npcIdx, int reason)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return;
    int id = (int)NPC[npcIdx].Type;
    auto it = s_npcCallbacks.find(id);
    if(it != s_npcCallbacks.end() && it->second.onKill != XTECH_NOREF)
    {
        refGet(s_L, it->second.onKill);
        pushNPC(s_L, npcIdx);
        lua_pushinteger(s_L, reason);
        if(lua_pcall(s_L, 2, 0, 0) != 0)
            reportError(s_L, "onKillNPC");
    }
}

bool onPlayerHurt(int plrIdx)
{
    if(!s_L) return false;
    lua_getglobal(s_L, "onPlayerHurt");
    if(!lua_isfunction(s_L, -1))
    {
        lua_pop(s_L, 1);
        return false;
    }
    pushPlayer(s_L, plrIdx);
    if(lua_pcall(s_L, 1, 1, 0) != 0)
    {
        reportError(s_L, "onPlayerHurt");
        return false;
    }
    bool cancel = lua_toboolean(s_L, -1) != 0;
    lua_pop(s_L, 1);
    return cancel;
}

bool onDrawPlayer(Player_t& p, int Z, int sX, int sY, XTColor color)
{
    (void)Z; (void)color;
    int plrIdx = 1;
    for(int i = 1; i <= numPlayers; ++i)
    {
        if(&Player[i] == &p) { plrIdx = i; break; }
    }
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    bool skipVanilla = s_hideSprite[slot];

    if(!s_L) return skipVanilla;
    lua_getglobal(s_L, "onDrawPlayer");
    if(lua_isfunction(s_L, -1))
    {
        pushPlayer(s_L, plrIdx);
        lua_pushinteger(s_L, sX);
        lua_pushinteger(s_L, sY);
        if(lua_pcall(s_L, 3, 1, 0) != 0)
            reportError(s_L, "onDrawPlayer");
        else
        {
            if(lua_toboolean(s_L, -1))
                skipVanilla = true;
            lua_pop(s_L, 1);
        }
    }
    else
        lua_pop(s_L, 1);

    return skipVanilla;
}

} // namespace LuaEngine
