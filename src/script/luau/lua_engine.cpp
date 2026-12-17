#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <memory>
#include <type_traits>

#include <lua.h>
#include <luacode.h>
#include <lualib.h>

#include <Utils/files.h>
#include <AppPath/app_path.h>
#include <Utils/dir_list_ci.h>
#include <Logger/logger.h>
#include <fmt_format_ne.h>

#include "global_constants.h"
#include "globals.h"
#include "global_dirs.h"
#include "game_main.h"
#include "npc.h"
#include "npc_id.h"
#include "npc_traits.h"
#include "npc/npc_queues.h"
#include "player.h"
#include "main/menu_main.h"
#include "config.h"
#include <SDL2/SDL_rwops.h>
#include "player/player_effect.h"
#include "sdl_proxy/sdl_stdinc.h"
#include "sdl_proxy/mixer.h"
#include "blocks.h"
#include "layers.h"
#include "effect.h"
#include "eff_id.h"
#include "sound.h"
#include "gfx.h"
#include "graphics.h"
#include "core/render.h"
#include "main/trees.h"
#include "location.h"

#include "script/luau/lua_engine.h"

void saveCustomPowerupsToDisk();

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
    int onTickEnd = XTECH_NOREF;
    int onTouch = XTECH_NOREF;
    int onHarm = XTECH_NOREF;
    int onKill = XTECH_NOREF;
    int onDraw = XTECH_NOREF;
    bool hasSpeed = false;
    double speed = 1.0;
    bool dontMove = false;
    bool isWalker = false;
    bool luaHandlesSpeed = false;
    bool powerup = false;
    bool isInteractable = false;
    bool hasHarmTypes = false;
    bool unhittable = false;
    bool canProjUsedHarm = false;
    bool canHeldHarm = false;
    bool canJumpHarm = true;
    bool canProjHarm = true;
    bool canTailHarm = true;
    bool canSwordHarm = true;
    bool canSpinHarm = true;
    bool canBelowHarm = true;
};

struct KeyStatePrev
{
    bool left=false, right=false, up=false, down=false;
    bool jump=false, altJump=false, run=false, altRun=false, drop=false, start=false;
};

lua_State* s_L = nullptr;
bool s_loaded = false;
uint64_t s_tickCount = 0;

std::string s_lastError;
int s_errorTimer = 0;
std::string s_statusMsg;
int s_statusTimer = 0;

bool s_savedOrigPhys = false;
int s_origJumpHeight = 20;
num_t s_origJumpVelocity = 0_n;
int s_origNPCJumpHeight = 22;
int s_origHeadJumpHeight = 22;
int s_origBlockJumpHeight = 25;
num_t s_origPlayerGrav = 0_n;
int s_origRunSpeed = 6;
int s_origWalkSpeed = 3;
int s_origPlrW[6][15] = {};
int s_origPlrH[6][15] = {};
int s_origPlrDH[6][15] = {};

constexpr int MAX_PLR_SLOTS = 16;
std::string s_sessionPowerup[MAX_PLR_SLOTS];
int s_sessionItemId[MAX_PLR_SLOTS] = {};
std::string s_charCustomPowerup[6];
int s_charCustomItemId[6] = {};
int s_charState[6] = {};
int s_charHeldBonus[6] = {};
static std::vector<int> s_smb3Inventory;
static bool s_worldInvOpen = false;
static int s_worldInvCursor = 0;
static int s_worldInvScroll = 0;
static bool s_worldInvPrevDrop = false;
static bool s_worldInvPrevAltRun = false;
static bool s_worldInvPrevLeft = false;
static bool s_worldInvPrevRight = false;
static bool s_worldInvPrevJump = false;
static bool s_worldInvPrevAltJump = false;
static bool s_worldInvPrevStart = false;
static bool s_worldInvBlockEnter = false;
static bool s_pendingStarman = false;
static std::unique_ptr<StdPicture> s_titleBoxPic;
static bool s_titleBoxTried = false;
static bool s_worldCloudActive = false;
static bool s_pendingWorldHammer = false;
static int s_pendingHammerInvIdx = -1;
static std::string s_pendingAnchorLevelPath;
static std::string s_entryPowerup[MAX_PLR_SLOTS];
static int s_entryItemId[MAX_PLR_SLOTS] = {};
static int s_entryState[MAX_PLR_SLOTS] = {};
static bool s_entryDone = false;
static bool s_inLevelRestart = false;
static std::unique_ptr<StdPicture> s_cloudPic;
static bool s_cloudTried = false;
static bool s_anchorAnimActive = false;
static double s_anchorShipX = 0.0;
static double s_anchorShipY = 0.0;
static int s_anchorAnimTick = 0;
static std::string s_anchorTargetPath;
int s_lastWatchState[MAX_PLR_SLOTS] = {};
int s_lastWatchHeld[MAX_PLR_SLOTS] = {};
std::string s_lastWatchCp[MAX_PLR_SLOTS];
std::string s_customPowerup[MAX_PLR_SLOTS];
int s_customPowerupTexId[MAX_PLR_SLOTS] = {};
bool s_hideSprite[MAX_PLR_SLOTS] = {};
int s_plrDataRef[MAX_PLR_SLOTS];
KeyStatePrev s_prevKeys[MAX_PLR_SLOTS];
KeyStatePrev s_rawKeys[MAX_PLR_SLOTS];
std::unordered_map<int, double> s_plrMemExtra[MAX_PLR_SLOTS];

int s_npcDataRef[maxNPCs + 1];
bool s_npcInited[maxNPCs + 1] = {};
int s_npcLastType[maxNPCs + 1] = {};
std::unordered_map<int, double> s_npcMemExtra[maxNPCs + 1];

std::unordered_map<int, NpcCallbacks> s_npcCallbacks;
std::vector<std::unique_ptr<StdPicture>> s_images;
std::unordered_map<std::string, int> s_imageCache;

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

static void* l_alloc(void* ud, void* ptr, size_t osize, size_t nsize)
{
    (void)ud; (void)osize;
    if(nsize == 0) { free(ptr); return nullptr; }
    return realloc(ptr, nsize);
}

static void reportError(lua_State* L, const char* where)
{
    const char* msg = lua_tostring(L, -1);
    std::string err = fmt::sprintf_ne("[%s] %s", where, msg ? msg : "unknown error");
    pLogWarning("%s", err.c_str());
    if(s_errorTimer <= 0 || s_lastError.empty())
        s_lastError = err;
    else if(s_lastError.size() < 260)
        s_lastError += "\n" + err;
    s_errorTimer = 420;
    lua_pop(L, 1);
}

static inline void regFn(lua_State* L, const char* name, lua_CFunction fn)
{
    lua_pushcfunction(L, fn, name);
    lua_setfield(L, -2, name);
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

static std::string s_cachedAppPath;
static std::vector<std::unique_ptr<DirListCI>> s_globalDirs;
static std::unordered_map<std::string, std::unique_ptr<DirListCI>> s_subDirCache;

static void ensureGlobalDirsCached()
{
    if(s_cachedAppPath == AppPath && !s_globalDirs.empty())
        return;
    s_cachedAppPath = AppPath;
    s_globalDirs.clear();
    s_subDirCache.clear();
    static const char* folders[] = {"", "scripts/", "LuaScriptsLib/", "powerups/", "graphics/npc/", "npc/", "sound/", "sounds/"};
    for(const char* fld : folders)
    {
        auto d = std::make_unique<DirListCI>();
        d->setCurDir(AppPath + fld);
        s_globalDirs.push_back(std::move(d));
    }
}

static std::string resolveFileAny(const std::string& relPath, bool checkGlobalAssets = true)
{
    if(relPath.empty()) return "";
    if(relPath[0] == '/' || relPath.find("://") != std::string::npos ||
       relPath.rfind("saf:", 0) == 0 || relPath.rfind("content:", 0) == 0 ||
       (relPath.size() > 2 && relPath[1] == ':'))
    {
        if(Files::fileExists(relPath))
            return relPath;
    }

    // Handle subdirectories (like powerups/file.ini) by splitting and scanning subfolder with DirListCI
    auto slash = relPath.find_last_of('/');
    if(slash != std::string::npos)
    {
        std::string sub = relPath.substr(0, slash + 1);
        std::string fn = relPath.substr(slash + 1);
        auto addSlash = [](std::string b) { if(!b.empty() && b.back() != '/') b += '/'; return b; };
        static std::unordered_map<std::string, std::unique_ptr<DirListCI>> s_localSubDirCache;
        auto getSubDir = [&](const std::string& dp) -> DirListCI& {
            if(s_localSubDirCache.size() > 256) s_localSubDirCache.clear();
            auto& ptr = s_localSubDirCache[dp];
            if(!ptr) { ptr = std::make_unique<DirListCI>(); ptr->setCurDir(dp); }
            return *ptr;
        };
        auto firstSeg = sub.substr(0, sub.find('/'));
        bool isRel = (firstSeg == "." || firstSeg == "..");
        if(!g_dirCustom.getCurDir().empty() && (isRel || g_dirCustom.dirExistsCI(firstSeg))) {
            std::string p = getSubDir(addSlash(g_dirCustom.getCurDir()) + sub).resolveFileCaseExistsAbs(fn);
            if(!p.empty()) return p;
        }
        if(!g_dirEpisode.getCurDir().empty() && (isRel || g_dirEpisode.dirExistsCI(firstSeg))) {
            std::string p = getSubDir(addSlash(g_dirEpisode.getCurDir()) + sub).resolveFileCaseExistsAbs(fn);
            if(!p.empty()) return p;
        }
    }

    std::string p = g_dirCustom.resolveFileCaseExistsAbs(relPath);
    if(!p.empty()) return p;
    p = g_dirEpisode.resolveFileCaseExistsAbs(relPath);
    if(!p.empty()) return p;

    if(checkGlobalAssets)
    {
        ensureGlobalDirsCached();
        auto pos = relPath.find_last_of('/');
        if(pos != std::string::npos)
        {
            std::string sub = relPath.substr(0, pos + 1);
            std::string fn = relPath.substr(pos + 1);
            auto& dPtr = s_subDirCache[sub];
            if(!dPtr)
            {
                dPtr = std::make_unique<DirListCI>();
                dPtr->setCurDir(AppPath + sub);
            }
            p = dPtr->resolveFileCaseExistsAbs(fn);
            if(!p.empty()) return p;
            auto addSlashG = [](std::string b) { if(!b.empty() && b.back() != '/') b += '/'; return b; };
            static std::unordered_map<std::string, std::unique_ptr<DirListCI>> s_globalSubDirCache;
            for(const auto& d : s_globalDirs)
            {
                if(d->getCurDir().empty()) continue;
                std::string dp = addSlashG(d->getCurDir()) + sub;
                if(s_globalSubDirCache.size() > 256) s_globalSubDirCache.clear();
                auto& gPtr = s_globalSubDirCache[dp];
                if(!gPtr) { gPtr = std::make_unique<DirListCI>(); gPtr->setCurDir(dp); }
                p = gPtr->resolveFileCaseExistsAbs(fn);
                if(!p.empty()) return p;
            }
        }
        for(const auto& d : s_globalDirs)
        {
            p = d->resolveFileCaseExistsAbs(relPath);
            if(!p.empty()) return p;
        }
    }
    return "";
}

static std::unordered_map<std::string, std::string> s_luauBytecodeCache;

static std::string preprocessLuauBreakFallback(const std::string& src)
{
    std::string out;
    out.reserve(src.size() + 64);
    size_t n = src.size(), i = 0;
    auto prevNonWs = [&]() -> char {
        for(size_t j = out.size(); j > 0; --j)
        {
            char c = out[j - 1];
            if(c != ' ' && c != '\t' && c != '\r' && c != '\n') return c;
        }
        return 0;
    };
    while(i < n)
    {
        if(src[i] == '-' && i + 1 < n && src[i + 1] == '-')
        {
            if(i + 3 < n && src[i + 2] == '[' && src[i + 3] == '[')
            {
                size_t e = src.find("]]", i + 4);
                size_t len = (e == std::string::npos) ? (n - i) : (e + 2 - i);
                out.append(src, i, len); i += len; continue;
            }
            size_t e = src.find('\n', i);
            size_t len = (e == std::string::npos) ? (n - i) : (e - i);
            out.append(src, i, len); i += len; continue;
        }
        if(src[i] == '\'' || src[i] == '"')
        {
            char q = src[i]; out.push_back(q); ++i;
            while(i < n)
            {
                char c = src[i++]; out.push_back(c);
                if(c == '\\' && i < n) out.push_back(src[i++]);
                else if(c == q) break;
            }
            continue;
        }
        if(src[i] == '[' && i + 1 < n && src[i + 1] == '[')
        {
            size_t e = src.find("]]", i + 2);
            size_t len = (e == std::string::npos) ? (n - i) : (e + 2 - i);
            out.append(src, i, len); i += len; continue;
        }
        if((src[i] >= 'a' && src[i] <= 'z') || (src[i] >= 'A' && src[i] <= 'Z') || src[i] == '_')
        {
            size_t j = i;
            while(j < n && ((src[j] >= 'a' && src[j] <= 'z') || (src[j] >= 'A' && src[j] <= 'Z') || (src[j] >= '0' && src[j] <= '9') || src[j] == '_')) ++j;
            if(j - i == 5 && src.compare(i, 5, "break") == 0)
            {
                char p = prevNonWs();
                size_t k = j;
                while(k < n && (src[k] == ' ' || src[k] == '\t' || src[k] == '\r' || src[k] == '\n')) ++k;
                char nxt = (k < n) ? src[k] : 0;
                if(p != '.' && p != ':' && nxt != '=')
                {
                    out.append("do break end");
                    i = j;
                    continue;
                }
            }
            out.append(src, i, j - i);
            i = j;
            continue;
        }
        out.push_back(src[i++]);
    }
    return out;
}

static bool compileAndPushChunk(lua_State* L, const std::string& path, const char* chunkName)
{
    auto it = s_luauBytecodeCache.find(path);
    if(it != s_luauBytecodeCache.end())
    {
        int res = luau_load(L, chunkName, it->second.data(), it->second.size(), 0);
        if(res == 0) return true;
        reportError(L, chunkName);
        return false;
    }
    Files::Data d = Files::load_file(path);
    if(d.empty())
        return false;
    size_t bcSize = 0;
    char* bc = luau_compile(d.c_str(), d.size(), nullptr, &bcSize);
    if(!bc)
        return false;
    std::string compiled(bc, bcSize);
    free(bc);
    int res = luau_load(L, chunkName, compiled.data(), compiled.size(), 0);
    if(res != 0)
    {
        std::string srcStr(d.c_str(), d.size());
        std::string fixed = preprocessLuauBreakFallback(srcStr);
        if(fixed != srcStr)
        {
            size_t bcSize2 = 0;
            char* bc2 = luau_compile(fixed.c_str(), fixed.size(), nullptr, &bcSize2);
            if(bc2)
            {
                std::string compiled2(bc2, bcSize2);
                free(bc2);
                lua_pop(L, 1);
                res = luau_load(L, chunkName, compiled2.data(), compiled2.size(), 0);
                if(res == 0)
                    compiled = std::move(compiled2);
            }
        }
    }
    if(res != 0)
    {
        reportError(L, chunkName);
        return false;
    }
    s_luauBytecodeCache.emplace(path, std::move(compiled));
    return true;
}


struct FrameOffset { int offX = 0; int offY = 0; bool valid = false; bool duck = false; };
struct PlayerCalib { int height = 0; int height_duck = 0; int width = 0; std::unordered_map<int, FrameOffset> frames; };
static std::vector<PlayerCalib> s_playerCalibs;
static int s_customPowerupIniId[MAX_PLR_SLOTS] = {};
static int s_customPowerupItemId[MAX_PLR_SLOTS] = {};
int s_shootAnimTimer[MAX_PLR_SLOTS] = {};
int s_hideNextDraw[MAX_PLR_SLOTS] = {};
static std::unordered_map<int, double> s_npcFloatAi1;
static std::unordered_map<int, double> s_npcFloatAi2;
static bool s_npcChuckInit[maxNPCs + 1] = {};
static inline bool isChuckEnemyId(int id) { return (id >= 311 && id <= 318) || (id >= 324 && id <= 335) || id == 774; }
uint64_t s_npcUid[maxNPCs + 1] = {};
uint64_t s_nextNpcUid = 1;
std::unordered_map<uint64_t, int> s_uidToIdx;

struct CustomSfxEntry { Mix_Chunk* chunk = nullptr; };
std::vector<CustomSfxEntry> s_customSfx;
std::unordered_map<std::string, int> s_customSfxCache;
constexpr int MAX_SFX_CHANS = 64;
uint64_t s_chanToken[MAX_SFX_CHANS] = {};
uint64_t s_nextChanToken = 1;
int s_prevFireCD[MAX_PLR_SLOTS] = {};
static bool s_grabSideEnabled = true;
static bool s_grabTopEnabled = true;
static bool s_grabShellEnabled = true;
struct PlrWeightEntry { int id; double w; };
static std::vector<PlrWeightEntry> s_plrWeights[MAX_PLR_SLOTS];
static int s_nextWeightId = 1;

static int loadPlayerIniCalib(const std::string& filename)
{
    std::string p = resolveFileAny(filename, true);
    if(p.empty()) p = resolveFileAny("powerups/" + filename, true);
    if(p.empty()) return 0;
    static std::unordered_map<std::string, PlayerCalib> s_calibFileCache;
    if(auto cit = s_calibFileCache.find(p); cit != s_calibFileCache.end()) {
        s_playerCalibs.push_back(cit->second);
        return (int)s_playerCalibs.size();
    }
    Files::Data d = Files::load_file(p);
    if(d.empty()) return 0;

    s_playerCalibs.emplace_back();
    PlayerCalib& cal = s_playerCalibs.back();

    std::string text(d.c_str(), d.size());
    size_t pos = 0;
    int curCol = -1, curRow = -1;
    while(pos < text.size())
    {
        size_t eol = text.find('\n', pos);
        if(eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        if(!line.empty() && line.back() == '\r') line.pop_back();
        while(!line.empty() && std::isspace((unsigned char)line.front())) line.erase(line.begin());
        while(!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        if(line.empty() || line[0] == ';') continue;

        if(line.front() == '[' && line.back() == ']')
        {
            std::string sec = line.substr(1, line.size() - 2);
            for(char& ch : sec) ch = (char)std::tolower((unsigned char)ch);
            curCol = -1; curRow = -1;
            if(sec == "common") { curCol = -2; curRow = -2; }
            else
            {
                int c = 0, r = 0;
                if(sscanf(sec.c_str(), "frame-%d-%d", &c, &r) == 2)
                {
                    curCol = c; curRow = r;
                }
            }
            continue;
        }
        if(curCol == -2)
        {
            auto eq = line.find('=');
            if(eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            for(char& ch : k) ch = (char)std::tolower((unsigned char)ch);
            while(!k.empty() && std::isspace((unsigned char)k.back())) k.pop_back();
            while(!v.empty() && std::isspace((unsigned char)v.front())) v.erase(v.begin());
            if(k == "height") cal.height = std::atoi(v.c_str());
            else if(k == "height-duck") cal.height_duck = std::atoi(v.c_str());
            else if(k == "width") cal.width = std::atoi(v.c_str());
            continue;
        }
        if(curCol >= 0 && curRow >= 0)
        {
            auto eq = line.find('=');
            if(eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            for(char& ch : k) ch = (char)std::tolower((unsigned char)ch);
            while(!k.empty() && std::isspace((unsigned char)k.back())) k.pop_back();
            while(!v.empty() && std::isspace((unsigned char)v.front())) v.erase(v.begin());
            int key = curCol * 10 + curRow;
            if(k == "offsetx" || k == "offset-x") { cal.frames[key].offX = std::atoi(v.c_str()); cal.frames[key].valid = true; }
            else if(k == "offsety" || k == "offset-y") { cal.frames[key].offY = std::atoi(v.c_str()); cal.frames[key].valid = true; }
            else if(k == "duck") { cal.frames[key].duck = (v == "true" || v == "1" || v == "True" || v == "TRUE"); }
        }
    }
    if(s_calibFileCache.size() > 128) s_calibFileCache.clear();
    s_calibFileCache.emplace(p, cal);
    return (int)s_playerCalibs.size();
}

static int l_Graphics_loadPlayerIni(lua_State* L)
{
    const char* fn = luaL_checkstring(L, 1);
    lua_pushinteger(L, loadPlayerIniCalib(fn));
    return 1;
}

static std::unordered_map<std::string, std::vector<std::pair<std::string, std::string>>> s_npcIniRawCache;
static void parseNpcIniFile(int id, const std::string& path)
{
    if(id < 1 || id > maxNPCType || path.empty()) return;
    auto& t = NPCTraits[id];
    NpcCallbacks& cb = s_npcCallbacks[id];
    auto cacheIt = s_npcIniRawCache.find(path);
    if(cacheIt == s_npcIniRawCache.end())
    {
        Files::Data d = Files::load_file(path);
        if(d.empty()) return;
        std::vector<std::pair<std::string, std::string>> kvs;
        std::string text(d.c_str(), d.size());
        size_t pos = 0;
        auto trim = [](std::string& s) {
            while(!s.empty() && std::isspace((unsigned char)s.front())) s.erase(s.begin());
            while(!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
        };
        while(pos < text.size())
        {
            size_t eol = text.find('\n', pos);
            if(eol == std::string::npos) eol = text.size();
            std::string line = text.substr(pos, eol - pos);
            pos = eol + 1;
            if(!line.empty() && line.back() == '\r') line.pop_back();
            auto sc = line.find(';');
            if(sc != std::string::npos) line = line.substr(0, sc);
            auto eq = line.find('=');
            if(eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            trim(k); trim(v);
            for(char& c : k) c = (char)std::tolower((unsigned char)c);
            if(v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            kvs.emplace_back(std::move(k), std::move(v));
        }
        if(s_npcIniRawCache.size() > 768) s_npcIniRawCache.clear();
        cacheIt = s_npcIniRawCache.emplace(path, std::move(kvs)).first;
    }
    for(const auto& kv : cacheIt->second)
    {
        const std::string& k = kv.first;
        const std::string& v = kv.second;

        auto toI = [&]() { return std::atoi(v.c_str()); };
        auto toB = [&]() { return v == "1" || v == "true" || v == "TRUE"; };
        auto toD = [&]() { return std::atof(v.c_str()); };

        if(k == "width" || k == "physical-width") t.TWidth = (int16_t)toI();
        else if(k == "height" || k == "physical-height") t.THeight = (int16_t)toI();
        else if(k == "gfxwidth" || k == "gfx-width") t.WidthGFX = (int16_t)toI();
        else if(k == "gfxheight" || k == "gfx-height") t.HeightGFX = (int16_t)toI();
        else if(k == "gfxoffsetx" || k == "gfx-offset-x") t.FrameOffsetX = (int16_t)toI();
        else if(k == "gfxoffsety" || k == "gfx-offset-y") t.FrameOffsetY = (int16_t)toI();
        else if(k == "frames") t.TFrames = (int16_t)toI();
        else if(k == "framespeed" || k == "frame-delay") t.FrameSpeed = (int16_t)std::max(1, toI());
        else if(k == "framestyle" || k == "frame-style") t.FrameStyle = (int16_t)toI();
        else if(k == "nogravity" || k == "gravity") { if(k == "nogravity") t.NoGravity = toB(); else t.NoGravity = !toB(); }
        else if(k == "noblockcollision" || k == "collision-blocks") { if(k == "noblockcollision") t.NoClipping = toB(); else t.NoClipping = !toB(); }
        else if(k == "jumphurt" || k == "hurt-player-on-top") t.JumpHurt = toB();
        else if(k == "nohurt" || k == "kill-on-touch") { if(k == "nohurt") t.WontHurt = toB(); }
        else if(k == "is-bonus" || k == "isbonus" || k == "powerup") { if(toB()) { t.IsABonus = true; t.WontHurt = true; cb.powerup = true; } }
        else if(k == "speed") { cb.hasSpeed = true; cb.speed = toD(); t.Speedvar = dToNumf(cb.speed); }
    }
}

// ---- Userdata wrappers ----
struct PlrHandle { int idx; };
struct NpcHandle { int idx; uint64_t uid; };

static inline int resolveNpcIdx(const NpcHandle* u)
{
    if(!u) return 0;
    if(u->uid != 0)
    {
        auto it = s_uidToIdx.find(u->uid);
        return (it != s_uidToIdx.end()) ? it->second : 0;
    }
    return u->idx;
}

static bool s_weakLava = false;
static int s_blockLogicalId[maxBlocks + 1] = {};
static std::vector<int> s_freeSpawnedBlocks;

static int mapLogicalBlockTypeToVanilla(int id)
{
    if(id >= 1 && id <= maxBlockType) return id;
    if(id == 1378 || id == 1382) return 299;
    if(id == 1379 || id == 1383) return 300;
    if(id == 1380 || id == 1384) return 309;
    if(id == 1381 || id == 1385) return 310;
    return 1;
}

struct DeferredDrawBox {
    bool isTextured = false;
    int texId = 0;
    int x = 0, y = 0, w = 0, h = 0;
    int sx = 0, sy = 0, sw = 0, sh = 0;
    double rot = 0.0;
    unsigned int flip = 0;
    XTColor col = XTColor(255, 255, 255, 255);
};
static bool s_inPreDrawPlayer = false;
static bool s_drewPowerupThisFrame[MAX_PLR_SLOTS] = {};
static std::vector<DeferredDrawBox> s_deferredDraws;

struct BlkHandle { int idx; };
struct PlrKeysHandle { int idx; };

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
    if(s_npcUid[idx] == 0) { s_npcUid[idx] = ++s_nextNpcUid; s_uidToIdx[s_npcUid[idx]] = idx; }
    NpcHandle* u = (NpcHandle*)lua_newuserdata(L, sizeof(NpcHandle));
    u->idx = idx;
    u->uid = s_npcUid[idx];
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

// ---- Player methods & mem ----

static int l_plr_eq(lua_State* L)
{
    PlrHandle* a = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    PlrHandle* b = (PlrHandle*)luaL_checkudata(L, 2, "XTechPlayer");
    lua_pushboolean(L, (a && b && a->idx == b->idx) ? 1 : 0);
    return 1;
}

static int l_npc_eq(lua_State* L)
{
    if(!lua_isuserdata(L, 1) || !lua_isuserdata(L, 2))
    {
        lua_pushboolean(L, 0);
        return 1;
    }
    NpcHandle* a = (NpcHandle*)lua_touserdata(L, 1);
    NpcHandle* b = (NpcHandle*)lua_touserdata(L, 2);
    bool eq = (a && b) && ((a->uid != 0 && b->uid != 0) ? (a->uid == b->uid) : (a->idx == b->idx));
    lua_pushboolean(L, eq ? 1 : 0);
    return 1;
}

static int l_plr_harm(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx >= 1 && u->idx <= numPlayers) PlayerHurt(u->idx);
    return 0;
}

static int l_plr_kill(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx >= 1 && u->idx <= numPlayers) PlayerDead(u->idx);
    return 0;
}

static bool aabbOverlap(const Location_t& a, const Location_t& b);
static bool plrTouchesFloor(const Player_t& p)
{
    Location_t probe;
    probe.X = dToNum(numToD(p.Location.X) + 2.0);
    probe.Width = dToNum(std::max(2.0, numToD(p.Location.Width) - 4.0));
    probe.Y = dToNum(numToD(p.Location.Y) + numToD(p.Location.Height) - 1.0);
    probe.Height = dToNum(4.0);
    double feetY = numToD(p.Location.Y) + numToD(p.Location.Height);
    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden || Block[i].Invis || Block[i].Kill != 0 || (BlockNoClipping[Block[i].Type] && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type])) continue;
        if((BlockIsSizable[Block[i].Type] || BlockOnlyHitspot1[Block[i].Type]) && feetY > numToD(Block[i].Location.Y) + 8.0) continue;
        if(aabbOverlap(probe, Block[i].Location)) return true;
    }
    return false;
}

static int l_plr_isOnGround(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushboolean(L, 0); return 1; }
    const auto& p = Player[u->idx];
    double sy = numToD(p.Location.SpeedY);
    bool flatTouch = (sy >= -0.05 && sy <= numToD(Physics.PlayerGravity) + 0.05 && p.Jump == 0 && (sy == 0.0 || plrTouchesFloor(p)));
    bool ground = (p.StandingOnNPC != 0 || p.Slope != 0 || flatTouch);
    lua_pushboolean(L, ground ? 1 : 0);
    return 1;
}


static int plrTouchesWall(const Player_t& p, int dir)
{
    Location_t probe = p.Location;
    probe.X = dToNum(numToD(p.Location.X) + (dir < 0 ? -2.0 : numToD(p.Location.Width)));
    probe.Width = dToNum(2.0);
    probe.Y = dToNum(numToD(p.Location.Y) + 4.0);
    probe.Height = dToNum(std::max(4.0, numToD(p.Location.Height) - 8.0));
    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden || Block[i].Invis || Block[i].Kill != 0 || (BlockNoClipping[Block[i].Type] && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type])) continue;
        if(aabbOverlap(probe, Block[i].Location)) return 2;
    }
    return 0;
}

static int l_plr_mem(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushnumber(L, 0); return 1; }
    int off = (int)luaL_checkinteger(L, 2);
    int ftype = (int)luaL_checkinteger(L, 3);
    bool isSet = (lua_gettop(L) >= 4 && !lua_isnil(L, 4));
    auto& p = Player[u->idx];
    int slot = (u->idx < MAX_PLR_SLOTS) ? u->idx : 0;

    auto retVal = [&](double val) -> int {
        if(ftype == 6) lua_pushboolean(L, val != 0.0);
        else lua_pushnumber(L, val);
        return 1;
    };
    double inVal = 0.0;
    if(isSet) inVal = lua_isboolean(L, 4) ? (lua_toboolean(L, 4) ? 1.0 : 0.0) : lua_tonumber(L, 4);

    switch(off)
    {
    case 0x06: return retVal(0);
    case 0x14: return retVal(0);
    case 0x10C: if(isSet) p.MountSpecial = (vbint_t)inVal; return retVal(p.MountSpecial);
    case 0x0A: return retVal(0);
    case 0x34: return retVal(p.Wet);
    case 0x36: if(isSet) p.Wet = (inVal != 0) ? 2 : 0; return retVal(p.Wet > 0 ? 1 : 0);
    case 0x38: if(isSet) p.WetFrame = (inVal != 0); return retVal(p.WetFrame ? 1 : 0);
    case 0x40: if(isSet) p.FlyCount = (vbint_t)inVal; return retVal(p.FlyCount);
    case 0x66: if(isSet) { p.YoshiBlue = (inVal != 0); if(p.Mount == 3) p.CanFly2 = p.YoshiBlue; } return retVal(p.YoshiBlue ? 1 : 0);
    case 0x54: return retVal(p.Direction);
    case 0x10E: return retVal(p.MountOffsetY);
    case 0x118: if(isSet && inVal > 0) { s_shootAnimTimer[slot] = 14; p.FireBallCD2 = 14; } return retVal(s_shootAnimTimer[slot] > 0 ? 110 : 0);
    case 0x11C: if(isSet) p.Jump = (vbint_t)inVal; return retVal(p.Jump);
    case 0x142: if(isSet) p.Immune2 = (inVal != 0); return retVal(p.Immune2 ? 1 : 0);
    case 0x148: return retVal(plrTouchesWall(p, -1));
    case 0x14A: return retVal(p.Pinched.Top3 > 0 ? 2 : 0);
    case 0x14C: return retVal(plrTouchesWall(p, 1));
    case 0x14E: return retVal(p.Pinched.Bottom1 > 0 ? 2 : 0);
    case 0x0C: if(isSet) p.Fairy = (inVal != 0); return retVal(p.Fairy ? 1 : 0);
    case 0x18: if(isSet) p.CanFloat = (inVal != 0); return retVal(p.CanFloat ? 1 : 0);
    case 0x1C: if(isSet) p.FloatTime = (vbint_t)inVal; return retVal(p.FloatTime);
    case 0x56: if(isSet) p.Multiplier = (uint8_t)inVal; return retVal(p.Multiplier);
    case 0x26: if(isSet) p.GrabTime = (vbint_t)inVal; return retVal(p.GrabTime);
    case 0x3C: if(isSet) p.Slide = (inVal != 0); return retVal(p.Slide ? 1 : 0);
    case 0x44: if(isSet) p.ShellSurf = (inVal != 0); return retVal(p.ShellSurf ? 1 : 0);
    case 0x48: if(isSet) p.Slope = (vbint_t)inVal; return retVal(p.Slope);
    case 0x4A: if(isSet) p.Stoned = (inVal != 0); return retVal(p.Stoned ? 1 : 0);
    case 0x50: if(isSet) p.SpinJump = (inVal != 0); return retVal(p.SpinJump ? 1 : 0);
    case 0xBC: if(isSet) p.Dismount = (vbint_t)inVal; return retVal(p.Dismount);
    case 0x108: if(isSet) p.Mount = (vbint_t)inVal; return retVal(p.Mount);
    case 0x10A: if(isSet) p.MountType = (vbint_t)inVal; return retVal(p.MountType);
    case 0x112: if(isSet) { p.State = (vbint_t)inVal; SizeCheck(p); } return retVal(p.State);
    case 0x114: if(isSet) p.Frame = (vbint_t)inVal; return retVal(p.Frame);
    case 0x122:
    case 0x138: if(isSet) p.Effect = static_cast<decltype(p.Effect)>((int)inVal); return retVal((int)p.Effect);
    case 0x124: if(isSet) p.Effect2 = (vbint_t)inVal; return retVal(p.Effect2);
    case 0x12E: if(isSet) p.Duck = (inVal != 0); return retVal(p.Duck ? 1 : 0);
    case 0x13C: if(isSet) p.Dead = (inVal != 0); return retVal(p.Dead ? 1 : 0);
    case 0x13E: if(isSet) p.TimeToLive = (vbint_t)inVal; return retVal(p.TimeToLive);
    case 0x140: if(isSet) p.Immune = (vbint_t)inVal; return retVal(p.Immune);
    case 0x154:
        if(isSet)
        {
            int hv = (int)inVal;
            if(hv > 1 && (hv > numNPCs || NPC[hv].HoldingPlayer != u->idx) && (hv - 1) <= numNPCs && NPC[hv - 1].HoldingPlayer == u->idx)
                hv -= 1;
            p.HoldingNPC = (vbint_t)hv;
        }
        return retVal(p.HoldingNPC);
    case 0x158: if(isSet) p.HeldBonus = NPCID((int)inVal); return retVal((int)p.HeldBonus);
    case 0x15A: if(isSet) p.Section = (vbint_t)inVal; return retVal(p.Section);
    case 0x160: if(isSet) p.FireBallCD = (vbint_t)inVal; return retVal(p.FireBallCD);
    case 0x162: if(isSet) p.FireBallCD2 = (vbint_t)inVal; return retVal(p.FireBallCD2);
    case 0x164: if(isSet) p.TailCount = (vbint_t)inVal; return retVal(p.TailCount);
    case 0x16C: if(isSet) p.CanFly = (inVal != 0); return retVal(p.CanFly ? 1 : 0);
    case 0x16E: if(isSet) { p.CanFly2 = (inVal != 0); if(p.CanFly2 && p.Frame == 4 && p.Character != 5) p.Frame = 19; } return retVal(p.CanFly2 ? 1 : 0);
    case 0x170: if(isSet) p.FlyCount = (vbint_t)inVal; return retVal(p.FlyCount);
    case 0x176: if(isSet) p.StandingOnNPC = (vbint_t)inVal; return retVal(p.StandingOnNPC);
    default:
        if(isSet) s_plrMemExtra[slot][off] = inVal;
        return retVal(s_plrMemExtra[slot][off]);
    }
}

static void pushKeyState(lua_State* L, bool cur, bool prev)
{
    if(!cur) lua_pushboolean(L, 0);
    else if(!prev) lua_pushinteger(L, 1); // KEYS_PRESSED
    else lua_pushboolean(L, 1);           // KEYS_DOWN
}


static int l_plrkeys_index(lua_State* L)
{
    PlrKeysHandle* u = (PlrKeysHandle*)luaL_checkudata(L, 1, "XTechPlayerKeys");
    const char* k = luaL_checkstring(L, 2);
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushboolean(L, 0); return 1; }
    const auto& p = Player[u->idx];
    int slot = (u->idx < MAX_PLR_SLOTS) ? u->idx : 0;
    const auto& prev = s_prevKeys[slot];
    if(strcmp(k, "left") == 0) pushKeyState(L, p.Controls.Left, prev.left);
    else if(strcmp(k, "right") == 0) pushKeyState(L, p.Controls.Right, prev.right);
    else if(strcmp(k, "up") == 0) pushKeyState(L, p.Controls.Up, prev.up);
    else if(strcmp(k, "down") == 0) pushKeyState(L, p.Controls.Down, prev.down);
    else if(strcmp(k, "jump") == 0) pushKeyState(L, p.Controls.Jump, prev.jump);
    else if(strcmp(k, "altJump") == 0) pushKeyState(L, p.Controls.AltJump, prev.altJump);
    else if(strcmp(k, "run") == 0) pushKeyState(L, p.Controls.Run, prev.run);
    else if(strcmp(k, "altRun") == 0) pushKeyState(L, p.Controls.AltRun, prev.altRun);
    else if(strcmp(k, "drop") == 0) pushKeyState(L, p.Controls.Drop, prev.drop);
    else if(strcmp(k, "start") == 0) pushKeyState(L, p.Controls.Start, prev.start);
    else lua_pushboolean(L, 0);
    return 1;
}

static int l_plrkeys_newindex(lua_State* L)
{
    PlrKeysHandle* u = (PlrKeysHandle*)luaL_checkudata(L, 1, "XTechPlayerKeys");
    const char* k = luaL_checkstring(L, 2);
    if(u->idx < 1 || u->idx > numPlayers) return 0;
    bool val = lua_toboolean(L, 3) != 0;
    auto& c = Player[u->idx].Controls;
    if(strcmp(k, "left") == 0) c.Left = val;
    else if(strcmp(k, "right") == 0) c.Right = val;
    else if(strcmp(k, "up") == 0) c.Up = val;
    else if(strcmp(k, "down") == 0) c.Down = val;
    else if(strcmp(k, "jump") == 0) c.Jump = val;
    else if(strcmp(k, "altJump") == 0) c.AltJump = val;
    else if(strcmp(k, "run") == 0) c.Run = val;
    else if(strcmp(k, "altRun") == 0) c.AltRun = val;
    else if(strcmp(k, "drop") == 0) c.Drop = val;
    else if(strcmp(k, "start") == 0) c.Start = val;
    return 0;
}

static int l_plrrawkeys_index(lua_State* L)
{
    PlrKeysHandle* u = (PlrKeysHandle*)luaL_checkudata(L, 1, "XTechPlayerRawKeys");
    const char* k = luaL_checkstring(L, 2);
    if(u->idx < 1 || u->idx > numPlayers) { lua_pushboolean(L, 0); return 1; }
    int slot = (u->idx < MAX_PLR_SLOTS) ? u->idx : 0;
    const auto& cur = s_rawKeys[slot];
    const auto& prev = s_prevKeys[slot];
    if(strcmp(k, "left") == 0) pushKeyState(L, cur.left, prev.left);
    else if(strcmp(k, "right") == 0) pushKeyState(L, cur.right, prev.right);
    else if(strcmp(k, "up") == 0) pushKeyState(L, cur.up, prev.up);
    else if(strcmp(k, "down") == 0) pushKeyState(L, cur.down, prev.down);
    else if(strcmp(k, "jump") == 0) pushKeyState(L, cur.jump, prev.jump);
    else if(strcmp(k, "altJump") == 0) pushKeyState(L, cur.altJump, prev.altJump);
    else if(strcmp(k, "run") == 0) pushKeyState(L, cur.run, prev.run);
    else if(strcmp(k, "altRun") == 0) pushKeyState(L, cur.altRun, prev.altRun);
    else if(strcmp(k, "drop") == 0) pushKeyState(L, cur.drop, prev.drop);
    else if(strcmp(k, "start") == 0) pushKeyState(L, cur.start, prev.start);
    else lua_pushboolean(L, 0);
    return 1;
}
static int l_plrrawkeys_newindex(lua_State*) { return 0; }

static int l_plr_render(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    if(u->idx < 1 || u->idx > numPlayers || !lua_istable(L, 2)) return 0;
    const auto& p = Player[u->idx];
    lua_getfield(L, 2, "target");
    if(lua_istable(L, -1))
    {
        lua_getfield(L, -1, "_isCaptureBuffer");
        bool isBuf = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        if(isBuf)
        {
            lua_getfield(L, -1, "_draws");
            if(lua_istable(L, -1))
            {
                int n = (int)lua_objlen(L, -1);
                lua_newtable(L);
                lua_pushboolean(L, 1); lua_setfield(L, -2, "_isPlayerRender");
                lua_pushinteger(L, u->idx); lua_setfield(L, -2, "playerIdx");
                lua_getfield(L, 2, "frame");
                lua_pushinteger(L, lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : (int)p.Frame);
                lua_setfield(L, -3, "frame");
                lua_pop(L, 1);
                lua_getfield(L, 2, "direction");
                lua_pushinteger(L, lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : (int)p.Direction);
                lua_setfield(L, -3, "direction");
                lua_pop(L, 1);
                lua_getfield(L, 2, "x");
                if(lua_isnumber(L, -1)) lua_setfield(L, -2, "x"); else lua_pop(L, 1);
                lua_getfield(L, 2, "y");
                if(lua_isnumber(L, -1)) lua_setfield(L, -2, "y"); else lua_pop(L, 1);
                lua_getfield(L, 2, "color");
                if(!lua_isnil(L, -1)) lua_setfield(L, -2, "color"); else lua_pop(L, 1);
                lua_rawseti(L, -2, n + 1);
            }
            lua_pop(L, 2);
            return 0;
        }
    }
    lua_pop(L, 1);
    return 0;
}

static int l_plr_collide(lua_State* LL)
{
    PlrHandle* pu = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
    if(pu->idx < 1 || pu->idx > numPlayers || (!lua_istable(LL, 2) && !lua_isuserdata(LL, 2))) { lua_pushboolean(LL, 0); return 1; }
    const Location_t& pl = Player[pu->idx].Location;
    double px = numToD(pl.X), py = numToD(pl.Y), pw = numToD(pl.Width), ph = numToD(pl.Height);
    lua_getfield(LL, 2, "x"); double ox = lua_isnumber(LL, -1) ? lua_tonumber(LL, -1) : 0; lua_pop(LL, 1);
    lua_getfield(LL, 2, "y"); double oy = lua_isnumber(LL, -1) ? lua_tonumber(LL, -1) : 0; lua_pop(LL, 1);
    lua_getfield(LL, 2, "width"); double ow = lua_isnumber(LL, -1) ? lua_tonumber(LL, -1) : 0; lua_pop(LL, 1);
    lua_getfield(LL, 2, "height"); double oh = lua_isnumber(LL, -1) ? lua_tonumber(LL, -1) : 0; lua_pop(LL, 1);
    lua_pushboolean(LL, (px < ox + ow && px + pw > ox && py < oy + oh && py + ph > oy) ? 1 : 0);
    return 1;
}

static int l_plr_index(lua_State* L)
{
    PlrHandle* u = (PlrHandle*)luaL_checkudata(L, 1, "XTechPlayer");
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "__type") == 0) { lua_pushstring(L, "Player"); return 1; }
    if(strcmp(k, "isInvincible") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        bool inv = (u->idx >= 1 && u->idx <= numPlayers && (Player[u->idx].Immune > 0 || Player[u->idx].Immune2 || Player[u->idx].InvincibilityTime > 0));
        lua_pushboolean(LL, inv ? 1 : 0);
        return 1;
    }, "isInvincible"); return 1; }
    if(strcmp(k, "harm") == 0) { lua_pushcfunction(L, l_plr_harm, "harm"); return 1; }
    if(strcmp(k, "kill") == 0) { lua_pushcfunction(L, l_plr_kill, "kill"); return 1; }
    if(strcmp(k, "getFrame") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        lua_pushinteger(LL, (u->idx >= 1 && u->idx <= numPlayers) ? (int)Player[u->idx].Frame : 1);
        return 1;
    }, "getFrame"); return 1; }
    if(strcmp(k, "getCostume") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        lua_pushnil(LL);
        return 1;
    }, "getCostume"); return 1; }
    if(strcmp(k, "setFrame") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        if(u->idx >= 1 && u->idx <= numPlayers) { int fr = (int)lua_tointeger(LL, 2); Player[u->idx].Frame = (vbint_t)fr; if((fr >= 50 || fr <= -50) && u->idx < MAX_PLR_SLOTS) s_hideNextDraw[u->idx] = 2; }
        return 0;
    }, "setFrame"); return 1; }
    if(strcmp(k, "getCurrentPlayerSetting") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        int c = (u->idx >= 1 && u->idx <= numPlayers) ? (int)Player[u->idx].Character : 1;
        int st = (u->idx >= 1 && u->idx <= numPlayers) ? (int)Player[u->idx].State : 2;
        if(c < 1 || c > 5) c = 1;
        if(st < 1 || st > numStates) st = 2;
        lua_newtable(LL);
        lua_pushinteger(LL, c); lua_setfield(LL, -2, "_c");
        lua_pushinteger(LL, st); lua_setfield(LL, -2, "_s");
        luaL_getmetatable(LL, "XTechPlayerSettings");
        lua_setmetatable(LL, -2);
        return 1;
    }, "getCurrentPlayerSetting"); return 1; }
    if(strcmp(k, "collide") == 0) { lua_pushcfunction(L, l_plr_collide, "collide"); return 1; }
    if(strcmp(k, "isOnGround") == 0) { lua_pushcfunction(L, l_plr_isOnGround, "isOnGround"); return 1; }
    if(strcmp(k, "isGroundTouching") == 0) { lua_pushcfunction(L, l_plr_isOnGround, "isGroundTouching"); return 1; }
    if(strcmp(k, "isClimbing") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        lua_pushboolean(LL, (u->idx >= 1 && u->idx <= numPlayers && Player[u->idx].Vine > 0) ? 1 : 0);
        return 1;
    }, "isClimbing"); return 1; }
    if(strcmp(k, "isDead") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        lua_pushboolean(LL, (u->idx >= 1 && u->idx <= numPlayers && Player[u->idx].Dead) ? 1 : 0);
        return 1;
    }, "isDead"); return 1; }
    if(strcmp(k, "isUnderwater") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        lua_pushboolean(LL, (u->idx >= 1 && u->idx <= numPlayers && Player[u->idx].Wet > 0) ? 1 : 0);
        return 1;
    }, "isUnderwater"); return 1; }
    if(strcmp(k, "attachWeight") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        double w = lua_isnumber(LL, 2) ? lua_tonumber(LL, 2) : 0.0;
        int slot = (u->idx >= 1 && u->idx < MAX_PLR_SLOTS) ? u->idx : 0;
        int id = s_nextWeightId++;
        s_plrWeights[slot].push_back({id, w});
        lua_pushinteger(LL, id);
        return 1;
    }, "attachWeight"); return 1; }
    if(strcmp(k, "detachWeight") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        PlrHandle* u = (PlrHandle*)luaL_checkudata(LL, 1, "XTechPlayer");
        int id = lua_isnumber(LL, 2) ? (int)lua_tointeger(LL, 2) : 0;
        int slot = (u->idx >= 1 && u->idx < MAX_PLR_SLOTS) ? u->idx : 0;
        auto& vec = s_plrWeights[slot];
        for(size_t i = 0; i < vec.size(); ++i) { if(vec[i].id == id) { vec.erase(vec.begin() + i); break; } }
        return 0;
    }, "detachWeight"); return 1; }
    if(strcmp(k, "render") == 0) { lua_pushcfunction(L, l_plr_render, "render"); return 1; }
    if(strcmp(k, "mem") == 0) { lua_pushcfunction(L, l_plr_mem, "mem"); return 1; }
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
    else if(strcmp(k, "deathTimer") == 0) lua_pushinteger(L, (int)p.TimeToLive);
    else if(strcmp(k, "forcedState") == 0)
    {
        int fs = (int)p.Effect;
        if(fs == (PLREFF_TURN_TO_STATE + 4) || fs == (PLREFF_GROW_TO_STATE + 4) || fs == (PLREFF_STATE_TO_BIG + 4))
            fs = 5;
        lua_pushinteger(L, fs);
    }
    else if(strcmp(k, "forcedTimer") == 0) lua_pushinteger(L, (int)p.Effect2);
    else if(strcmp(k, "climbing") == 0) lua_pushboolean(L, p.Vine > 0);
    else if(strcmp(k, "inLaunchBarrel") == 0 || strcmp(k, "inClearPipe") == 0) lua_pushboolean(L, 0);
    else if(strcmp(k, "ducking") == 0) lua_pushboolean(L, p.Duck);
    else if(strcmp(k, "downKeyPressing") == 0) lua_pushboolean(L, p.Controls.Down);
    else if(strcmp(k, "upKeyPressing") == 0) lua_pushboolean(L, p.Controls.Up);
    else if(strcmp(k, "leftKeyPressing") == 0) lua_pushboolean(L, p.Controls.Left);
    else if(strcmp(k, "rightKeyPressing") == 0) lua_pushboolean(L, p.Controls.Right);
    else if(strcmp(k, "isDucking") == 0) lua_pushboolean(L, p.Duck);
    else if(strcmp(k, "hasStarman") == 0) lua_pushboolean(L, p.InvincibilityTime > 0);
    else if(strcmp(k, "collisionGroup") == 0) lua_pushinteger(L, 0);
    else if(strcmp(k, "rolling") == 0) lua_pushboolean(L, p.Rolling);
    else if(strcmp(k, "holdingNPC") == 0) { if(p.HoldingNPC > 0) pushNPC(L, p.HoldingNPC); else lua_pushnil(L); }
    else if(strcmp(k, "holdingNPCIdx") == 0) lua_pushinteger(L, (int)p.HoldingNPC);
    else if(strcmp(k, "heldBonus") == 0 || strcmp(k, "reservePowerup") == 0) lua_pushinteger(L, (int)p.HeldBonus);
    else if(strcmp(k, "section") == 0) lua_pushinteger(L, (int)p.Section);
    else if(strcmp(k, "standingOnNPC") == 0) lua_pushinteger(L, (int)p.StandingOnNPC);
    else if(strcmp(k, "standingNPC") == 0) { if(p.StandingOnNPC > 0) pushNPC(L, p.StandingOnNPC); else lua_pushnil(L); }
    else if(strcmp(k, "sectionObj") == 0)
    {
        int sec = (int)p.Section;
        if(sec < 0 || sec > maxSections) sec = 0;
        double bLeft = numToD(level[sec].X);
        double bTop = numToD(level[sec].Y);
        double bRight = numToD(level[sec].Width);
        double bBottom = numToD(level[sec].Height);
        if(bBottom <= bTop) bBottom = bTop + 600.0;
        if(bRight <= bLeft) bRight = bLeft + 800.0;
        lua_newtable(L);
        lua_newtable(L);
        lua_pushnumber(L, bLeft); lua_setfield(L, -2, "left");
        lua_pushnumber(L, bTop); lua_setfield(L, -2, "top");
        lua_pushnumber(L, bRight); lua_setfield(L, -2, "right");
        lua_pushnumber(L, bBottom); lua_setfield(L, -2, "bottom");
        lua_setfield(L, -2, "boundary");
    }
    else if(strcmp(k, "isSpinJumping") == 0) lua_pushboolean(L, p.SpinJump);
    else if(strcmp(k, "slope") == 0) lua_pushinteger(L, (int)p.Slope);
    else if(strcmp(k, "customPowerup") == 0) lua_pushstring(L, s_customPowerup[slot].c_str());
    else if(strcmp(k, "customPowerupTex") == 0) lua_pushinteger(L, s_customPowerupTexId[slot]);
    else if(strcmp(k, "customPowerupIni") == 0) lua_pushinteger(L, s_customPowerupIniId[slot]);
    else if(strcmp(k, "customPowerupItem") == 0) lua_pushinteger(L, s_customPowerupItemId[slot]);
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
    else if(strcmp(k, "isMega") == 0) lua_pushboolean(L, 0);
    else if(strcmp(k, "BlinkTimer") == 0 || strcmp(k, "blinkTimer") == 0) lua_pushinteger(L, (int)p.Immune);
    else if(strcmp(k, "keys") == 0)
    {
        PlrKeysHandle* uk = (PlrKeysHandle*)lua_newuserdata(L, sizeof(PlrKeysHandle));
        uk->idx = u->idx;
        luaL_getmetatable(L, "XTechPlayerKeys");
        lua_setmetatable(L, -2);
    }
    else if(strcmp(k, "rawKeys") == 0)
    {
        PlrKeysHandle* uk = (PlrKeysHandle*)lua_newuserdata(L, sizeof(PlrKeysHandle));
        uk->idx = u->idx;
        luaL_getmetatable(L, "XTechPlayerRawKeys");
        lua_setmetatable(L, -2);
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
    else if(strcmp(k, "powerup") == 0) { p.State = (vbint_t)lua_tointeger(L, 3); SizeCheck(p); }
    else if(strcmp(k, "character") == 0) { p.Character = (vbint_t)lua_tointeger(L, 3); SizeCheck(p); }
    else if(strcmp(k, "mount") == 0) p.Mount = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "mountType") == 0) p.MountType = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frame") == 0) { int fr = (int)lua_tointeger(L, 3); p.Frame = (vbint_t)fr; if(fr >= 50 || fr <= -50) s_hideNextDraw[slot] = 2; }
    else if(strcmp(k, "immune") == 0) p.Immune = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "invincibility") == 0) p.InvincibilityTime = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "forcedState") == 0)
    {
        int fs = (int)lua_tointeger(L, 3);
        if(fs == 5) fs = PLREFF_TURN_TO_STATE + 4;
        p.Effect = static_cast<decltype(p.Effect)>(fs);
    }
    else if(strcmp(k, "forcedTimer") == 0) p.Effect2 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "ducking") == 0) p.Duck = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "rolling") == 0) p.Rolling = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "heldBonus") == 0 || strcmp(k, "reservePowerup") == 0) p.HeldBonus = NPCID((int)lua_tointeger(L, 3));
    else if(strcmp(k, "customPowerup") == 0)
    {
        const char* s = lua_tostring(L, 3);
        s_customPowerup[slot] = s ? s : "";
        s_sessionPowerup[slot] = s_customPowerup[slot];
        if(s_customPowerup[slot].empty()) { s_customPowerupTexId[slot] = 0; s_customPowerupIniId[slot] = 0; s_customPowerupItemId[slot] = 0; s_sessionItemId[slot] = 0; }
        saveCustomPowerupsToDisk();
    }
    else if(strcmp(k, "customPowerupTex") == 0) { s_customPowerupTexId[slot] = lua_isnumber(L, 3) ? (int)lua_tointeger(L, 3) : 0; if(lua_istable(L, 3)) { lua_getfield(L, 3, "id"); if(lua_isnumber(L, -1)) s_customPowerupTexId[slot] = (int)lua_tointeger(L, -1); lua_pop(L, 1); } }
    else if(strcmp(k, "customPowerupIni") == 0) { s_customPowerupIniId[slot] = (int)lua_tointeger(L, 3); SizeCheck(p); }
    else if(strcmp(k, "customPowerupItem") == 0) { s_customPowerupItemId[slot] = (int)lua_tointeger(L, 3); s_sessionItemId[slot] = s_customPowerupItemId[slot]; saveCustomPowerupsToDisk(); }
    else if(strcmp(k, "hideSprite") == 0) s_hideSprite[slot] = lua_toboolean(L, 3) != 0;
    return 0;
}

// ---- NPC methods & mem ----
static int l_npc_kill(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    int reason = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 9;
    if(rIdx >= 1 && rIdx <= numNPCs && (u->uid == 0 || s_npcUid[rIdx] == u->uid))
    {
        NPC[rIdx].Killed = (vbint_t)reason;
        NPCQueues::Killed.push_back(rIdx);
    }
    return 0;
}

static int l_npc_harm(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    int reason = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (int)lua_tointeger(L, 2) : 3;
    bool explicitCulprit = (lua_gettop(L) >= 3 && !lua_isnil(L, 3));
    int defCulprit = (reason == 1 || reason == 7 || reason == 8 || reason == 10) ? 1 : 0;
    int culprit = explicitCulprit ? (int)lua_tointeger(L, 3) : defCulprit;
    if(rIdx >= 1 && rIdx <= numNPCs && NPC[rIdx].Killed == 0)
    {
        NPC[0].Multiplier = 0;
        uint8_t savedPlrMult = 0;
        bool resetPlrMult = (!explicitCulprit && culprit >= 1 && culprit <= numPlayers);
        if(resetPlrMult) { savedPlrMult = Player[culprit].Multiplier; Player[culprit].Multiplier = 0; }
        NPCHit(rIdx, reason, culprit);
        NPC[0].Multiplier = 0;
        if(resetPlrMult) Player[culprit].Multiplier = savedPlrMult;
    }
    return 0;
}

static bool aabbOverlap(const Location_t& a, const Location_t& b)
{
    return numToD(a.X) < numToD(b.X) + numToD(b.Width) &&
           numToD(a.X) + numToD(a.Width) > numToD(b.X) &&
           numToD(a.Y) < numToD(b.Y) + numToD(b.Height) &&
           numToD(a.Y) + numToD(a.Height) > numToD(b.Y);
}


static int l_npc_collect(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    int plrIdx = 1;
    if(lua_gettop(L) >= 2 && lua_isuserdata(L, 2))
    {
        PlrHandle* p = (PlrHandle*)lua_touserdata(L, 2);
        if(p) plrIdx = p->idx;
    }
    if(rIdx >= 1 && rIdx <= numNPCs && NPC[rIdx].Killed == 0)
    {
        TouchBonus(plrIdx, rIdx);
        if(NPC[rIdx].Killed == 0)
        {
            NPC[rIdx].Killed = 9;
            NPCQueues::Killed.push_back(rIdx);
        }
    }
    return 0;
}

static int l_npc_transform(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    int newId = (int)luaL_checkinteger(L, 2);
    if(rIdx >= 1 && rIdx <= numNPCs && newId >= 1 && newId <= maxNPCType)
    {
        auto& n = NPC[rIdx];
        double cx = numToD(n.Location.X) + numToD(n.Location.Width) * 0.5;
        double bot = numToD(n.Location.Y) + numToD(n.Location.Height);
        n.Type = NPCID(newId);
        n.Location.Width = (num_t)NPCTraits[newId].TWidth;
        n.Location.Height = (num_t)NPCTraits[newId].THeight;
        n.Location.X = dToNum(cx - numToD(n.Location.Width) * 0.5);
        n.Location.Y = dToNum(bot - numToD(n.Location.Height));
        n.Frame = 0; n.FrameCount = 0;
        if(n.Direction == 0) n.Direction = -1;
        if(lua_gettop(L) >= 3 && lua_toboolean(L, 3))
            NewEffect(EFFID_SMOKE_S3, n.Location);
        s_npcLastType[rIdx] = newId;
        s_npcInited[rIdx] = false;
    }
    return 0;
}

static bool npcTouchesBlockEdge(const Location_t& loc, int side)
{
    Location_t probe = loc;
    if(side == 0) { probe.X = dToNum(numToD(loc.X) - 2.5); probe.Width = dToNum(2.5); probe.Y = dToNum(numToD(loc.Y) + 3.0); probe.Height = dToNum(std::max(2.0, numToD(loc.Height) - 8.0)); }
    else if(side == 1) { probe.X = dToNum(numToD(loc.X) + numToD(loc.Width)); probe.Width = dToNum(2.5); probe.Y = dToNum(numToD(loc.Y) + 3.0); probe.Height = dToNum(std::max(2.0, numToD(loc.Height) - 8.0)); }
    else if(side == 2) { probe.Y = dToNum(numToD(loc.Y) - 2.5); probe.Height = dToNum(2.5); probe.X = dToNum(numToD(loc.X) + 1.0); probe.Width = dToNum(std::max(2.0, numToD(loc.Width) - 2.0)); }
    else { probe.Y = dToNum(numToD(loc.Y) + numToD(loc.Height)); probe.Height = dToNum(2.5); probe.X = dToNum(numToD(loc.X) + 1.0); probe.Width = dToNum(std::max(2.0, numToD(loc.Width) - 2.0)); }

    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden || Block[i].Invis || Block[i].Kill != 0 || (BlockNoClipping[Block[i].Type] && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type])) continue;
        int bt = Block[i].Type;
        if(!aabbOverlap(probe, Block[i].Location)) continue;
        if(BlockSlope[bt] != 0)
        {
            double bx = numToD(Block[i].Location.X), by = numToD(Block[i].Location.Y);
            double bw = std::max(1.0, numToD(Block[i].Location.Width)), bh = numToD(Block[i].Location.Height);
            double nx = numToD(loc.X), ny = numToD(loc.Y), nw = numToD(loc.Width), nh = numToD(loc.Height);
            if(BlockSlope[bt] < 0)
            {
                if(side == 1) continue;
                if(side == 2) { if(ny >= by + bh - 3.0) return true; continue; }
                if(side == 0) { if(nx >= bx + bw - 1.5 && ny + nh > by + std::min(18.0, bh * 0.55)) return true; continue; }
                double t = std::max(0.0, std::min(1.0, ((nx + nw) - bx) / bw));
                if(ny + nh >= by + bh * (1.0 - t) - 2.5) return true;
                continue;
            }
            else
            {
                if(side == 0) continue;
                if(side == 2) { if(ny >= by + bh - 3.0) return true; continue; }
                if(side == 1) { if(nx + nw <= bx + 1.5 && ny + nh > by + std::min(18.0, bh * 0.55)) return true; continue; }
                double t = std::max(0.0, std::min(1.0, (nx - bx) / bw));
                if(ny + nh >= by + bh * t - 2.5) return true;
                continue;
            }
        }
        if(BlockSlope2[bt] != 0)
        {
            double bx = numToD(Block[i].Location.X), by = numToD(Block[i].Location.Y);
            double bw = std::max(1.0, numToD(Block[i].Location.Width)), bh = numToD(Block[i].Location.Height);
            double nx = numToD(loc.X), ny = numToD(loc.Y), nw = numToD(loc.Width), nh = numToD(loc.Height);
            if(side == 3) { if(ny + nh <= by + 3.0) return true; continue; }
            if(BlockSlope2[bt] < 0)
            {
                if(side == 0) continue;
                if(side == 1 && !(nx + nw <= bx + 4.0 && ny < by + bh - 4.0)) continue;
            }
            else
            {
                if(side == 1) continue;
                if(side == 0 && !(nx >= bx + bw - 4.0 && ny < by + bh - 4.0)) continue;
            }
            return true;
        }
        if(BlockIsSizable[bt] || BlockOnlyHitspot1[bt])
        {
            if(side != 3) continue;
            if(numToD(loc.Y) + numToD(loc.Height) > numToD(Block[i].Location.Y) + 10.0) continue;
        }
        if(side == 0 || side == 1)
        {
            double bx = numToD(Block[i].Location.X), by = numToD(Block[i].Location.Y);
            double bw = numToD(Block[i].Location.Width);
            double ny = numToD(loc.Y), nh = numToD(loc.Height);
            if(ny + nh <= by + 18.0)
            {
                bool slopeSeam = false;
                for(int j = 1; j <= numBlock; ++j)
                {
                    if(j == i || Block[j].Hidden || Block[j].Invis || Block[j].Kill != 0) continue;
                    int sbt = Block[j].Type;
                    if(BlockSlope[sbt] == 0) continue;
                    double sx = numToD(Block[j].Location.X), sy = numToD(Block[j].Location.Y);
                    double sw = numToD(Block[j].Location.Width), sh = numToD(Block[j].Location.Height);
                    if(sx < bx + bw && sx + sw > bx && std::abs((sy + sh) - by) <= 2.5) { slopeSeam = true; break; }
                    if(BlockSlope[sbt] < 0 && std::abs((sx + sw) - bx) <= 2.5 && std::abs(sy - by) <= 2.5) { slopeSeam = true; break; }
                    if(BlockSlope[sbt] > 0 && std::abs(sx - (bx + bw)) <= 2.5 && std::abs(sy - by) <= 2.5) { slopeSeam = true; break; }
                }
                if(slopeSeam) continue;
            }
        }
        return true;
    }
    return false;
}

static int l_npc_collidesWith(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    if(rIdx < 1 || rIdx > numNPCs) { lua_pushboolean(L, 0); return 1; }
    const Location_t& a = NPC[rIdx].Location;
    if(lua_isuserdata(L, 2) && lua_getmetatable(L, 2))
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
                int n2Idx = resolveNpcIdx(n2);
                if(n2 && n2Idx >= 1 && n2Idx <= numNPCs)
                {
                    lua_pushboolean(L, aabbOverlap(a, NPC[n2Idx].Location));
                    return 1;
                }
            }
        }
    }
    lua_pushboolean(L, 0);
    return 1;
}

static int l_npc_mem(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    if(rIdx < 1 || rIdx > numNPCs) { lua_pushnumber(L, 0); return 1; }
    int off = (int)luaL_checkinteger(L, 2);
    int ftype = (int)luaL_checkinteger(L, 3);
    bool isSet = (lua_gettop(L) >= 4 && !lua_isnil(L, 4));
    auto& n = NPC[rIdx];

    auto retVal = [&](double val) -> int {
        if(ftype == 6) lua_pushboolean(L, val != 0.0);
        else lua_pushnumber(L, val);
        return 1;
    };
    double inVal = 0.0;
    if(isSet) inVal = lua_isboolean(L, 4) ? (lua_toboolean(L, 4) ? 1.0 : 0.0) : lua_tonumber(L, 4);

    switch(off)
    {
    case 0x64: return retVal(n.Generator ? 1 : 0);
    case 0x120: if(isSet) n.TurnAround = (inVal != 0); return retVal(n.TurnAround ? 1 : 0);
    case 0x124: if(isSet) n.Active = (inVal != 0); return retVal(n.Active ? 1 : 0);
    case 0x26: if(isSet) n.TailCD = (uint8_t)inVal; return retVal(n.TailCD);
    case 0x18: if(isSet) n.Location.SpeedX = dToNum(inVal); return retVal(numToD(n.Location.SpeedX));
    case 0x1C: if(isSet) n.Wet = (vbint_t)inVal; return retVal(n.Wet);
    case 0x22: if(isSet) n.Slope = (vbint_t)inVal; return retVal(n.Slope);
    case 0x122: if(isSet) { n.Killed = (vbint_t)inVal; if(n.Killed != 0) NPCQueues::Killed.push_back(rIdx); } return retVal(n.Killed);
    case 0x156: if(isSet) n.Immune = (vbint_t)inVal; return retVal(n.Immune);
    case 0xA8: if(isSet) n.DefaultLocationX = dToNum(inVal); return retVal(numToD(n.DefaultLocationX));
    case 0xB0: if(isSet) n.DefaultLocationY = dToNum(inVal); return retVal(numToD(n.DefaultLocationY));
    case 0xE0: if(isSet) n.Special2 = (vbint_t)inVal; return retVal(n.Special2);
    case 0xE2: if(isSet) n.Type = NPCID((int)inVal); return retVal((int)n.Type);
    case 0xF0: if(isSet) n.Special = (vbint_t)inVal; return retVal(n.Special);
    case 0xF8: if(isSet) n.Special2 = (vbint_t)inVal; return retVal(n.Special2);
    case 0x12A: if(isSet) n.TimeLeft = (vbint_t)inVal; return retVal(n.TimeLeft);
    case 0x12C: if(isSet) n.HoldingPlayer = (vbint_t)inVal; return retVal(n.HoldingPlayer);
    case 0x12E: if(isSet) n.CantHurt = (vbint_t)inVal; return retVal(n.CantHurt);
    case 0x130: if(isSet) n.CantHurtPlayer = (vbint_t)inVal; return retVal(n.CantHurtPlayer);
    case 0x132: if(isSet) { n.BattleOwner = (vbint_t)(inVal != 0 ? 1 : 0); if(inVal != 0) n.Projectile = true; } return retVal((n.BattleOwner != 0 || n.Projectile) ? 1 : 0);
    case 0x136: if(isSet) n.Projectile = (inVal != 0); return retVal(n.Projectile ? 1 : 0);
    case 0x138: if(isSet) n.Effect = static_cast<decltype(n.Effect)>((int)inVal); return retVal((int)n.Effect);
    case 0x13C: if(isSet) n.CantHurt = (vbint_t)inVal; return retVal(n.CantHurt);
    case 0x146: if(isSet) n.Section = (uint8_t)inVal; return retVal(n.Section);
    default:
        if(isSet) s_npcMemExtra[rIdx][off] = inVal;
        return retVal(s_npcMemExtra[rIdx][off]);
    }
}

static int l_npc_index(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "__type") == 0) { lua_pushstring(L, "NPC"); return 1; }
    if(strcmp(k, "kill") == 0) { lua_pushcfunction(L, l_npc_kill, "kill"); return 1; }
    if(strcmp(k, "harm") == 0) { lua_pushcfunction(L, l_npc_harm, "harm"); return 1; }
    if(strcmp(k, "collidesWith") == 0) { lua_pushcfunction(L, l_npc_collidesWith, "collidesWith"); return 1; }
    if(strcmp(k, "collide") == 0) { lua_pushcfunction(L, l_npc_collidesWith, "collide"); return 1; }
    if(strcmp(k, "collect") == 0) { lua_pushcfunction(L, l_npc_collect, "collect"); return 1; }
    if(strcmp(k, "transform") == 0) { lua_pushcfunction(L, l_npc_transform, "transform"); return 1; }
    if(strcmp(k, "mem") == 0) { lua_pushcfunction(L, l_npc_mem, "mem"); return 1; }

    bool valid = (rIdx >= 1 && rIdx <= numNPCs && (u->uid == 0 || s_npcUid[rIdx] == u->uid));
    if(strcmp(k, "isValid") == 0) { lua_pushboolean(L, valid); return 1; }
    if(!valid || rIdx < 1 || rIdx > numNPCs)
    {
        if(u->uid != 0)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
            if(lua_istable(L, -1))
            {
                lua_pushnumber(L, (double)u->uid);
                lua_gettable(L, -2);
                if(lua_istable(L, -1))
                {
                    lua_getfield(L, -1, k);
                    lua_remove(L, -2);
                    lua_remove(L, -2);
                    return 1;
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_pushnil(L);
        return 1;
    }
    const auto& n = NPC[rIdx];

    if(strcmp(k, "idx") == 0) lua_pushinteger(L, rIdx);
    else if(strcmp(k, "id") == 0) lua_pushinteger(L, (int)n.Type);
    else if(strcmp(k, "x") == 0) lua_pushnumber(L, numToD(n.Location.X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, numToD(n.Location.Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(n.Location.Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(n.Location.Height));
    else if(strcmp(k, "speedX") == 0) lua_pushnumber(L, numToD(n.Location.SpeedX));
    else if(strcmp(k, "speedY") == 0) lua_pushnumber(L, numToD(n.Location.SpeedY));
    else if(strcmp(k, "direction") == 0) lua_pushinteger(L, (int)n.Direction);
    else if(strcmp(k, "frame") == 0) lua_pushinteger(L, (int)n.Frame);
    else if(strcmp(k, "animationFrame") == 0) lua_pushinteger(L, (int)n.Frame);
    else if(strcmp(k, "animationTimer") == 0) lua_pushinteger(L, (int)n.FrameCount);
    else if(strcmp(k, "collidesBlockLeft") == 0) lua_pushboolean(L, npcTouchesBlockEdge(n.Location, 0));
    else if(strcmp(k, "collidesBlockRight") == 0) lua_pushboolean(L, npcTouchesBlockEdge(n.Location, 1));
    else if(strcmp(k, "collidesBlockTop") == 0 || strcmp(k, "collidesBlockUp") == 0) lua_pushboolean(L, npcTouchesBlockEdge(n.Location, 2));
    else if(strcmp(k, "collidesBlockBottom") == 0) lua_pushboolean(L, npcTouchesBlockEdge(n.Location, 3));
    else if(strcmp(k, "frameCount") == 0) lua_pushinteger(L, (int)n.FrameCount);
    else if(strcmp(k, "active") == 0) lua_pushboolean(L, n.Active);
    else if(strcmp(k, "hidden") == 0 || strcmp(k, "isHidden") == 0) lua_pushboolean(L, n.Hidden);
    else if(strcmp(k, "isGenerator") == 0) lua_pushboolean(L, n.Generator);
    else if(strcmp(k, "friendly") == 0 || strcmp(k, "inert") == 0) lua_pushboolean(L, n.Inert);
    else if(strcmp(k, "isFriendly") == 0) lua_pushboolean(L, n.Inert);
    else if(strcmp(k, "heldIndex") == 0) lua_pushinteger(L, (int)n.HoldingPlayer);
    else if(strcmp(k, "killed") == 0) lua_pushinteger(L, (int)n.Killed);
    else if(strcmp(k, "despawnTimer") == 0) lua_pushinteger(L, (int)n.TimeLeft);
    else if(strcmp(k, "projectile") == 0 || strcmp(k, "isProjectile") == 0) lua_pushboolean(L, n.Projectile);
    else if(strcmp(k, "special") == 0 || strcmp(k, "ai1") == 0) { auto it = s_npcFloatAi1.find(rIdx); if(it != s_npcFloatAi1.end()) lua_pushnumber(L, it->second); else lua_pushinteger(L, (int)n.Special); }
    else if(strcmp(k, "special2") == 0 || strcmp(k, "ai2") == 0) { auto it = s_npcFloatAi2.find(rIdx); if(it != s_npcFloatAi2.end()) lua_pushnumber(L, it->second); else lua_pushinteger(L, (int)n.Special2); }
    else if(strcmp(k, "ai3") == 0) lua_pushinteger(L, (int)n.Special3);
    else if(strcmp(k, "ai4") == 0) lua_pushinteger(L, (int)n.Special4);
    else if(strcmp(k, "ai5") == 0) lua_pushinteger(L, (int)n.Special5);
    else if(strcmp(k, "section") == 0) lua_pushinteger(L, (int)n.Section);
    else if(strcmp(k, "variant") == 0) lua_pushinteger(L, (int)n.Variant);
    else if(strcmp(k, "holdingPlayer") == 0) lua_pushinteger(L, (int)n.HoldingPlayer);
    else if(strcmp(k, "spawnX") == 0) lua_pushnumber(L, numToD(n.DefaultLocationX));
    else if(strcmp(k, "spawnY") == 0) lua_pushnumber(L, numToD(n.DefaultLocationY));
    else if(strcmp(k, "spawnId") == 0) lua_pushinteger(L, (int)n.DefaultType);
    else if(strcmp(k, "dontMove") == 0 || strcmp(k, "dontmove") == 0)
    {
        bool dm = s_npcCallbacks[(int)n.Type].dontMove;
        if(u->uid != 0)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
            if(lua_istable(L, -1)) {
                lua_pushnumber(L, (double)u->uid); lua_gettable(L, -2);
                if(lua_istable(L, -1)) {
                    lua_getfield(L, -1, "dontMove");
                    if(lua_isboolean(L, -1)) dm = (lua_toboolean(L, -1) != 0);
                    lua_pop(L, 1);
                }
                lua_pop(L, 1);
            }
            lua_pop(L, 1);
        }
        lua_pushboolean(L, dm ? 1 : 0);
    }
    else if(strcmp(k, "noblockcollision") == 0) lua_pushboolean(L, NPCTraits[(int)n.Type].NoClipping);
    else if(strcmp(k, "forcedState") == 0) lua_pushinteger(L, (int)n.Effect);
    else if(strcmp(k, "forcedCounter1") == 0) lua_pushinteger(L, (int)n.Effect2);
    else if(strcmp(k, "layerObj") == 0) { lua_newtable(L); lua_pushboolean(L, (n.Layer >= 0 && n.Layer < numLayers) ? Layer[n.Layer].Hidden : n.Hidden); lua_setfield(L, -2, "isHidden"); }
    else if(strcmp(k, "layerName") == 0) lua_pushstring(L, "");
    else if(strcmp(k, "underwater") == 0) lua_pushboolean(L, n.Wet > 0);
    else if(strcmp(k, "data") == 0)
    {
        if(s_npcDataRef[rIdx] == XTECH_NOREF)
        {
            lua_newtable(L);
            lua_newtable(L);
            lua_setfield(L, -2, "_basegame");
            lua_newtable(L);
            lua_pushnumber(L, 0); lua_setfield(L, -2, "ledgeSeekRange");
            lua_pushnumber(L, 0.5); lua_setfield(L, -2, "ledgeJumpChance");
            lua_pushboolean(L, 0); lua_setfield(L, -2, "regularJumpNoBlockCollision");
            if((int)n.Type == 929)
            {
                lua_pushboolean(L, 0); lua_setfield(L, -2, "fireBallDirectionWhetherCounterClockwise");
                lua_pushinteger(L, 4); lua_setfield(L, -2, "fireBallNumber");
                lua_pushnumber(L, 2.0); lua_setfield(L, -2, "fireBallSpeed");
                lua_pushnumber(L, 48.0); lua_setfield(L, -2, "fireBallRadius");
                lua_pushboolean(L, 0); lua_setfield(L, -2, "ifGoombaChasePlayer");
            }
            lua_setfield(L, -2, "_settings");
            lua_pushvalue(L, -1);
            s_npcDataRef[rIdx] = refMake(L);
        }
        else
        {
            refGet(L, s_npcDataRef[rIdx]);
            lua_getfield(L, -1, "_basegame");
            if(lua_isnil(L, -1))
            {
                lua_pop(L, 1);
                lua_newtable(L);
                lua_setfield(L, -2, "_basegame");
            }
            else
                lua_pop(L, 1);
            lua_getfield(L, -1, "_settings");
            if(lua_isnil(L, -1))
            {
                lua_pop(L, 1);
                lua_newtable(L);
                lua_pushnumber(L, 0); lua_setfield(L, -2, "ledgeSeekRange");
                lua_pushnumber(L, 0.5); lua_setfield(L, -2, "ledgeJumpChance");
                lua_pushboolean(L, 0); lua_setfield(L, -2, "regularJumpNoBlockCollision");
                if((int)n.Type == 929)
                {
                    lua_pushboolean(L, 0); lua_setfield(L, -2, "fireBallDirectionWhetherCounterClockwise");
                    lua_pushinteger(L, 4); lua_setfield(L, -2, "fireBallNumber");
                    lua_pushnumber(L, 2.0); lua_setfield(L, -2, "fireBallSpeed");
                    lua_pushnumber(L, 48.0); lua_setfield(L, -2, "fireBallRadius");
                    lua_pushboolean(L, 0); lua_setfield(L, -2, "ifGoombaChasePlayer");
                }
                lua_setfield(L, -2, "_settings");
            }
            else
                lua_pop(L, 1);
        }
    }
    else
    {
        bool foundProp = false;
        if(u->uid != 0)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
            if(lua_istable(L, -1))
            {
                lua_pushnumber(L, (double)u->uid);
                lua_gettable(L, -2);
                if(lua_istable(L, -1))
                {
                    lua_getfield(L, -1, k);
                    if(!lua_isnil(L, -1)) { foundProp = true; lua_remove(L, -2); lua_remove(L, -2); }
                    else lua_pop(L, 3);
                }
                else lua_pop(L, 2);
            }
            else lua_pop(L, 1);
        }
        if(!foundProp)
        {
            if(s_npcDataRef[rIdx] != XTECH_NOREF)
            {
                refGet(L, s_npcDataRef[rIdx]);
                lua_getfield(L, -1, k);
                lua_remove(L, -2);
            }
            else
                lua_pushnil(L);
        }
    }
    return 1;
}

static int l_npc_newindex(lua_State* L)
{
    NpcHandle* u = (NpcHandle*)luaL_checkudata(L, 1, "XTechNPC");
    int rIdx = resolveNpcIdx(u);
    const char* k = luaL_checkstring(L, 2);
    if(rIdx < 1 || rIdx > numNPCs)
    {
        if(u->uid != 0 && strcmp(k, "canBeRemoved") == 0)
        {
            lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
            if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps"); }
            lua_pushnumber(L, (double)u->uid);
            lua_gettable(L, -2);
            if(!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushnumber(L, (double)u->uid); lua_pushvalue(L, -2); lua_settable(L, -4); }
            lua_pushvalue(L, 3);
            lua_setfield(L, -2, k);
            lua_pop(L, 2);
        }
        return 0;
    }
    auto& n = NPC[rIdx];

    if(strcmp(k, "id") == 0) n.Type = NPCID((int)lua_tointeger(L, 3));
    else if(strcmp(k, "x") == 0) { n.Location.X = dToNum(lua_tonumber(L, 3)); treeNPCUpdate(rIdx); }
    else if(strcmp(k, "y") == 0) { n.Location.Y = dToNum(lua_tonumber(L, 3)); treeNPCUpdate(rIdx); }
    else if(strcmp(k, "width") == 0) { n.Location.Width = dToNum(lua_tonumber(L, 3)); treeNPCUpdate(rIdx); }
    else if(strcmp(k, "height") == 0) { n.Location.Height = dToNum(lua_tonumber(L, 3)); treeNPCUpdate(rIdx); }
    else if(strcmp(k, "speedX") == 0) n.Location.SpeedX = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "speedY") == 0) n.Location.SpeedY = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "direction") == 0) n.Direction = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frame") == 0) n.Frame = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "animationFrame") == 0) n.Frame = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "animationTimer") == 0) n.FrameCount = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "frameCount") == 0) n.FrameCount = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "active") == 0) n.Active = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "hidden") == 0 || strcmp(k, "isHidden") == 0) n.Hidden = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "friendly") == 0 || strcmp(k, "inert") == 0) n.Inert = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "isFriendly") == 0 || strcmp(k, "friendly") == 0 || strcmp(k, "inert") == 0) n.Inert = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "heldIndex") == 0) n.HoldingPlayer = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "despawnTimer") == 0) n.TimeLeft = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "projectile") == 0 || strcmp(k, "isProjectile") == 0) n.Projectile = lua_toboolean(L, 3) != 0;
    else if(strcmp(k, "special") == 0 || strcmp(k, "ai1") == 0) { double dv = lua_tonumber(L, 3); s_npcFloatAi1[rIdx] = dv; n.Special = (vbint_t)(int)dv; }
    else if(strcmp(k, "special2") == 0 || strcmp(k, "ai2") == 0) { double dv = lua_tonumber(L, 3); s_npcFloatAi2[rIdx] = dv; n.Special2 = (vbint_t)(int)dv; }
    else if(strcmp(k, "ai3") == 0) n.Special3 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "ai4") == 0) n.Special4 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "ai5") == 0) n.Special5 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "variant") == 0) n.Variant = (uint8_t)lua_tointeger(L, 3);
    else if(strcmp(k, "cantHurt") == 0) n.CantHurt = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "noblockcollision") == 0) NPCTraits[(int)n.Type].NoClipping = (lua_toboolean(L, 3) != 0);
    else if(strcmp(k, "forcedState") == 0) n.Effect = static_cast<decltype(n.Effect)>((int)lua_tointeger(L, 3));
    else if(strcmp(k, "forcedCounter1") == 0) n.Effect2 = (vbint_t)lua_tointeger(L, 3);
    else if(strcmp(k, "dontMove") == 0 || strcmp(k, "dontmove") == 0)
    {
        if(u->uid == 0) { if(s_npcUid[rIdx] == 0) { s_npcUid[rIdx] = ++s_nextNpcUid; s_uidToIdx[s_npcUid[rIdx]] = rIdx; } u->uid = s_npcUid[rIdx]; }
        lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
        if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps"); }
        lua_pushnumber(L, (double)u->uid); lua_gettable(L, -2);
        if(!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushnumber(L, (double)u->uid); lua_pushvalue(L, -2); lua_settable(L, -4); }
        lua_pushboolean(L, lua_toboolean(L, 3) != 0);
        lua_setfield(L, -2, "dontMove");
        lua_pop(L, 2);
    }
    else
    {
        if(u->uid == 0)
        {
            if(s_npcUid[rIdx] == 0) { s_npcUid[rIdx] = ++s_nextNpcUid; s_uidToIdx[s_npcUid[rIdx]] = rIdx; }
            u->uid = s_npcUid[rIdx];
        }
        lua_getfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
        if(lua_isnil(L, -1))
        {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_setfield(L, LUA_REGISTRYINDEX, "_XTechNpcUidProps");
        }
        lua_pushnumber(L, (double)u->uid);
        lua_gettable(L, -2);
        if(!lua_istable(L, -1))
        {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushnumber(L, (double)u->uid);
            lua_pushvalue(L, -2);
            lua_settable(L, -4);
        }
        lua_pushvalue(L, 3);
        lua_setfield(L, -2, k);
        lua_pop(L, 2);
    }
    return 0;
}

// ---- Block methods & fields ----
static int l_blk_hit(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    int idx = u->idx;
    if(idx < 1 || idx > numBlock) return 0;
    bool fromTop = (lua_gettop(L) >= 2) ? (lua_toboolean(L, 2) != 0) : false;
    int plrIdx = 1;
    if(lua_gettop(L) >= 3)
    {
        if(lua_isnumber(L, 3)) plrIdx = (int)lua_tointeger(L, 3);
        else if(lua_isuserdata(L, 3))
        {
            PlrHandle* pu = (PlrHandle*)lua_touserdata(L, 3);
            if(pu && pu->idx >= 1 && pu->idx <= numPlayers) plrIdx = pu->idx;
        }
    }
    (void)fromTop; (void)plrIdx;
    BlockHit(idx);
    return 0;
}

static int l_blk_remove(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    int idx = u->idx;
    if(idx < 1 || idx > numBlock || Block[idx].Hidden) return 0;
    bool effect = (lua_gettop(L) >= 2 && !lua_isnil(L, 2)) ? (lua_toboolean(L, 2) != 0) : true;
    if(effect)
    {
        if(Block[idx].Kill == 0)
        {
            Block[idx].Kill = 9;
            if(iBlocks < maxBlocks)
                iBlock[++iBlocks] = idx;
        }
    }
    else
        KillBlock(idx, false);
    return 0;
}


static int l_blk_delete(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    int idx = u->idx;
    if(idx < 1 || idx > numBlock) return 0;
    Block[idx].Hidden = true;
    Block[idx].Type = 0;
    s_blockLogicalId[idx] = 0;
    syncLayersTrees_Block(idx);
    s_freeSpawnedBlocks.push_back(idx);
    return 0;
}

static int l_blk_collide(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    if(u->idx < 1 || u->idx > numBlock || Block[u->idx].Hidden) { lua_pushboolean(L, 0); return 1; }
    double ox = 0, oy = 0, ow = 0, oh = 0;
    if(lua_istable(L, 2) || lua_isuserdata(L, 2))
    {
        lua_getfield(L, 2, "x"); ox = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
        lua_getfield(L, 2, "y"); oy = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
        lua_getfield(L, 2, "width"); ow = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
        lua_getfield(L, 2, "height"); oh = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0.0; lua_pop(L, 1);
    }
    else { lua_pushboolean(L, 0); return 1; }
    const Location_t& bl = Block[u->idx].Location;
    double bx = numToD(bl.X), by = numToD(bl.Y), bw = numToD(bl.Width), bh = numToD(bl.Height);
    bool hit = (bx < ox + ow) && (bx + bw > ox) && (by < oy + oh) && (by + bh > oy);
    lua_pushboolean(L, hit ? 1 : 0);
    return 1;
}

static int l_blk_collidesWith(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    if(u->idx < 1 || u->idx > numBlock || Block[u->idx].Hidden || !lua_isuserdata(L, 2)) { lua_pushinteger(L, 0); return 1; }
    PlrHandle* p = (PlrHandle*)lua_touserdata(L, 2);
    if(!p || p->idx < 1 || p->idx > numPlayers) { lua_pushinteger(L, 0); return 1; }
    const Location_t& bl = Block[u->idx].Location;
    const Location_t& pl = Player[p->idx].Location;
    double px1 = numToD(pl.X) - 2.0, py1 = numToD(pl.Y) - 2.0;
    double px2 = numToD(pl.X) + numToD(pl.Width) + 2.0, py2 = numToD(pl.Y) + numToD(pl.Height) + 2.0;
    double bx1 = numToD(bl.X), by1 = numToD(bl.Y), bx2 = bx1 + numToD(bl.Width), by2 = by1 + numToD(bl.Height);
    if(px2 <= bx1 || px1 >= bx2 || py2 <= by1 || py1 >= by2) { lua_pushinteger(L, 0); return 1; }
    double dTop = std::abs(py2 - 2.0 - by1), dBot = std::abs(py1 + 2.0 - by2);
    double dLeft = std::abs(px2 - 2.0 - bx1), dRight = std::abs(px1 + 2.0 - bx2);
    double m = std::min({dTop, dBot, dLeft, dRight});
    if(m == dTop) lua_pushinteger(L, 1);
    else if(m == dRight) lua_pushinteger(L, 2);
    else if(m == dBot) lua_pushinteger(L, 3);
    else lua_pushinteger(L, 4);
    return 1;
}

static int l_blk_newindex(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    if(u->idx < 1 || u->idx > numBlock) return 0;
    const char* k = luaL_checkstring(L, 2);
    auto& b = Block[u->idx];
    if(strcmp(k, "x") == 0) { b.Location.X = dToNum(lua_tonumber(L, 3)); syncLayersTrees_Block(u->idx); }
    else if(strcmp(k, "y") == 0) { b.Location.Y = dToNum(lua_tonumber(L, 3)); syncLayersTrees_Block(u->idx); }
    else if(strcmp(k, "width") == 0) { b.Location.Width = dToNum(lua_tonumber(L, 3)); syncLayersTrees_Block(u->idx); }
    else if(strcmp(k, "height") == 0) { b.Location.Height = dToNum(lua_tonumber(L, 3)); syncLayersTrees_Block(u->idx); }
    else if(strcmp(k, "hidden") == 0 || strcmp(k, "isHidden") == 0) { b.Hidden = lua_toboolean(L, 3) != 0; syncLayersTrees_Block(u->idx); }
    else if(strcmp(k, "contentID") == 0) b.Special = (vbint_t)lua_tointeger(L, 3);
    return 0;
}

static int l_Block_spawn(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    double x = luaL_checknumber(L, 2);
    double y = luaL_checknumber(L, 3);
    int idx = 0;
    if(!s_freeSpawnedBlocks.empty()) { idx = s_freeSpawnedBlocks.back(); s_freeSpawnedBlocks.pop_back(); }
    else if(numBlock < maxBlocks - 10) idx = ++numBlock;
    if(idx <= 0) { lua_pushnil(L); return 1; }
    int physId = mapLogicalBlockTypeToVanilla(id);
    Block[idx] = Block_t();
    Block[idx].Type = (vbint_t)physId;
    Block[idx].DefaultType = (vbint_t)physId;
    s_blockLogicalId[idx] = (id > maxBlockType) ? id : 0;
    Block[idx].Location.X = dToNum(x);
    Block[idx].Location.Y = dToNum(y);
    Block[idx].Location.Width = dToNum(32.0);
    Block[idx].Location.Height = dToNum(32.0);
    Block[idx].Layer = 0;
    Block[idx].Hidden = false;
    if(BlocksSorted) BlocksSorted = false;
    syncLayersTrees_Block(idx);
    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechBlkData");
    if(lua_istable(L, -1)) { lua_pushnil(L); lua_rawseti(L, -2, idx); }
    lua_pop(L, 1);
    pushBlock(L, idx);
    return 1;
}

static int l_blk_index(lua_State* L)
{
    BlkHandle* u = (BlkHandle*)luaL_checkudata(L, 1, "XTechBlock");
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "__type") == 0) { lua_pushstring(L, "Block"); return 1; }
    if(strcmp(k, "hit") == 0) { lua_pushcfunction(L, l_blk_hit, "hit"); return 1; }
    if(strcmp(k, "remove") == 0) { lua_pushcfunction(L, l_blk_remove, "remove"); return 1; }
    if(strcmp(k, "delete") == 0) { lua_pushcfunction(L, l_blk_delete, "delete"); return 1; }
    if(strcmp(k, "collide") == 0) { lua_pushcfunction(L, l_blk_collide, "collide"); return 1; }
    if(strcmp(k, "collidesWith") == 0) { lua_pushcfunction(L, l_blk_collidesWith, "collidesWith"); return 1; }
    if(strcmp(k, "mem") == 0) { lua_pushcfunction(L, [](lua_State* LL) -> int {
        BlkHandle* bu = (BlkHandle*)luaL_checkudata(LL, 1, "XTechBlock");
        int off = (int)luaL_checkinteger(LL, 2);
        int ftype = (lua_gettop(LL) >= 3 && lua_isnumber(LL, 3)) ? (int)lua_tointeger(LL, 3) : 2;
        int val = 0;
        if(bu->idx >= 1 && bu->idx <= numBlock && (off == 0x5A || off == 0x5C || off == 0x1C))
            val = (Block[bu->idx].Hidden || Block[bu->idx].Invis) ? 1 : 0;
        if(ftype == 6) lua_pushboolean(LL, val != 0);
        else lua_pushinteger(LL, val);
        return 1;
    }, "mem"); return 1; }
    bool valid = (u->idx >= 1 && u->idx <= numBlock && !Block[u->idx].Hidden);
    if(strcmp(k, "isValid") == 0) { lua_pushboolean(L, valid); return 1; }
    if(u->idx < 1 || u->idx > numBlock) { lua_pushnil(L); return 1; }
    const auto& b = Block[u->idx];
    if(strcmp(k, "idx") == 0) lua_pushinteger(L, u->idx);
    else if(strcmp(k, "id") == 0) lua_pushinteger(L, s_blockLogicalId[u->idx] > 0 ? s_blockLogicalId[u->idx] : (int)b.Type);
    else if(strcmp(k, "x") == 0) lua_pushnumber(L, numToD(b.Location.X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, numToD(b.Location.Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(b.Location.Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(b.Location.Height));
    else if(strcmp(k, "speedX") == 0) lua_pushnumber(L, numToD(b.Location.SpeedX));
    else if(strcmp(k, "speedY") == 0) lua_pushnumber(L, numToD(b.Location.SpeedY));
    else if(strcmp(k, "hidden") == 0 || strcmp(k, "isHidden") == 0) lua_pushboolean(L, b.Hidden);
    else if(strcmp(k, "contentID") == 0) lua_pushinteger(L, (int)b.Special);
    else if(strcmp(k, "data") == 0)
    {
        lua_getfield(L, LUA_REGISTRYINDEX, "_XTechBlkData");
        if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "_XTechBlkData"); }
        lua_rawgeti(L, -1, u->idx);
        if(!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_rawseti(L, -3, u->idx); }
        lua_remove(L, -2);
    }
    else lua_pushnil(L);
    return 1;
}

// ---- Defines proxy ----
static int l_Defines_index(lua_State* L)
{
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "jumpheight") == 0) lua_pushinteger(L, Physics.PlayerJumpHeight);
    else if(strcmp(k, "jumpspeed") == 0) lua_pushnumber(L, numToD(Physics.PlayerJumpVelocity));
    else if(strcmp(k, "jumpheight_bounce") == 0) lua_pushinteger(L, Physics.PlayerNPCJumpHeight);
    else if(strcmp(k, "jumpheight_player") == 0) lua_pushinteger(L, Physics.PlayerHeadJumpHeight);
    else if(strcmp(k, "jumpheight_noteblock") == 0) lua_pushinteger(L, Physics.PlayerBlockJumpHeight);
    else if(strcmp(k, "player_grav") == 0) lua_pushnumber(L, numToD(Physics.PlayerGravity));
    else if(strcmp(k, "player_runspeed") == 0) lua_pushnumber(L, (double)Physics.PlayerRunSpeed - 0.25);
    else if(strcmp(k, "player_walkspeed") == 0) lua_pushinteger(L, Physics.PlayerWalkSpeed);
    else if(strcmp(k, "gravity") == 0) lua_pushinteger(L, Physics.PlayerTerminalVelocity);
    else if(strcmp(k, "npc_grav") == 0) lua_pushnumber(L, numToD(Physics.NPCGravity));
    else if(strcmp(k, "stophit") == 0 || strcmp(k, "stopHit") == 0) lua_pushinteger(L, StopHit);
    else if(strcmp(k, "levelFreeze") == 0) lua_pushboolean(L, 0);
    else if(strcmp(k, "weak_lava") == 0) lua_pushboolean(L, s_weakLava ? 1 : 0);
    else if(strcmp(k, "coinValue") == 0) lua_pushinteger(L, 1);
    else if(strcmp(k, "coin5Value") == 0) lua_pushinteger(L, 5);
    else if(strcmp(k, "coin20Value") == 0) lua_pushinteger(L, 20);
    else if(strcmp(k, "player_grabSideEnabled") == 0) lua_pushboolean(L, s_grabSideEnabled ? 1 : 0);
    else if(strcmp(k, "player_grabTopEnabled") == 0) lua_pushboolean(L, s_grabTopEnabled ? 1 : 0);
    else if(strcmp(k, "player_grabShellEnabled") == 0) lua_pushboolean(L, s_grabShellEnabled ? 1 : 0);
    else if(strncmp(k, "cheat_", 6) == 0) lua_pushboolean(L, 0);
    else { lua_rawget(L, 1); if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushnumber(L, 0); } }
    return 1;
}

static int l_Defines_newindex(lua_State* L)
{
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "weak_lava") == 0) s_weakLava = (lua_toboolean(L, 3) != 0);
    else if(strcmp(k, "stophit") == 0 || strcmp(k, "stopHit") == 0) StopHit = (int)lua_tointeger(L, 3);
    else if(strcmp(k, "jumpheight") == 0) Physics.PlayerJumpHeight = (int)lua_tointeger(L, 3);
    else if(strcmp(k, "jumpspeed") == 0) Physics.PlayerJumpVelocity = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "jumpheight_bounce") == 0) { double v = lua_tonumber(L, 3); Physics.PlayerNPCJumpHeight = (int)(v >= 0.0 ? v + 0.5 : v - 0.5); }
    else if(strcmp(k, "jumpheight_player") == 0) { double v = lua_tonumber(L, 3); Physics.PlayerHeadJumpHeight = (int)(v >= 0.0 ? v + 0.5 : v - 0.5); }
    else if(strcmp(k, "jumpheight_noteblock") == 0) { double v = lua_tonumber(L, 3); Physics.PlayerBlockJumpHeight = (int)(v >= 0.0 ? v + 0.5 : v - 0.5); }
    else if(strcmp(k, "player_grav") == 0) Physics.PlayerGravity = dToNum(lua_tonumber(L, 3));
    else if(strcmp(k, "player_runspeed") == 0) { double v = lua_tonumber(L, 3) + 0.25; Physics.PlayerRunSpeed = (int)(v >= 0.0 ? v + 0.5 : v - 0.5); }
    else if(strcmp(k, "player_walkspeed") == 0) Physics.PlayerWalkSpeed = (int)lua_tointeger(L, 3);
    else if(strcmp(k, "gravity") == 0) Physics.PlayerTerminalVelocity = (int)lua_tointeger(L, 3);
    else lua_rawset(L, 1);
    return 0;
}

// ---- Namespaces ----

static int l_PlayerSettings_index(lua_State* L)
{
    int c = 1, st = 2;
    lua_getfield(L, 1, "_c"); c = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    lua_getfield(L, 1, "_s"); st = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    if(c < 1 || c > 5) c = 1;
    if(st < 1 || st > numStates) st = 2;
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "hitboxWidth") == 0) lua_pushinteger(L, Physics.PlayerWidth[c][st]);
    else if(strcmp(k, "hitboxHeight") == 0) lua_pushinteger(L, Physics.PlayerHeight[c][st]);
    else if(strcmp(k, "hitboxDuckHeight") == 0) lua_pushinteger(L, Physics.PlayerDuckHeight[c][st]);
    else lua_pushnil(L);
    return 1;
}

static int l_PlayerSettings_newindex(lua_State* L)
{
    int c = 1, st = 2;
    lua_getfield(L, 1, "_c"); c = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    lua_getfield(L, 1, "_s"); st = (int)lua_tointeger(L, -1); lua_pop(L, 1);
    if(c < 1 || c > 5) c = 1;
    if(st < 1 || st > numStates) st = 2;
    const char* k = luaL_checkstring(L, 2);
    int v = (int)lua_tointeger(L, 3);
    bool changed = false;
    if(strcmp(k, "hitboxWidth") == 0 && Physics.PlayerWidth[c][st] != v) { Physics.PlayerWidth[c][st] = v; changed = true; }
    else if(strcmp(k, "hitboxHeight") == 0 && Physics.PlayerHeight[c][st] != v) { Physics.PlayerHeight[c][st] = v; changed = true; }
    else if(strcmp(k, "hitboxDuckHeight") == 0 && Physics.PlayerDuckHeight[c][st] != v) { Physics.PlayerDuckHeight[c][st] = v; changed = true; }
    if(changed)
        for(int i = 1; i <= numPlayers; ++i)
            if(Player[i].Character == c && Player[i].State == st) SizeCheck(Player[i]);
    return 0;
}

static int l_PlayerSettings_get(lua_State* L)
{
    int c = (int)luaL_checkinteger(L, 1);
    int st = (int)luaL_checkinteger(L, 2);
    lua_newtable(L);
    lua_pushinteger(L, c); lua_setfield(L, -2, "_c");
    lua_pushinteger(L, st); lua_setfield(L, -2, "_s");
    luaL_getmetatable(L, "XTechPlayerSettings");
    lua_setmetatable(L, -2);
    return 1;
}


static int l_Player_playTransform(lua_State* L)
{
    int plrIdx = (int)luaL_checkinteger(L, 1);
    int targetState = (int)luaL_checkinteger(L, 2);
    int itemId = (int)luaL_checkinteger(L, 3);
    bool isSmoke = (lua_gettop(L) >= 4) ? (lua_toboolean(L, 4) != 0) : false;
    bool onlyReserve = (lua_gettop(L) >= 5) ? (lua_toboolean(L, 5) != 0) : false;
    if(plrIdx < 1 || plrIdx > numPlayers) return 0;
    auto& p = Player[plrIdx];

    if(onlyReserve)
    {
        if(itemId > 0 && (int)p.HeldBonus != itemId)
        {
            p.HeldBonus = NPCID(itemId);
            saveCustomPowerupsToDisk();
        }
        return 0;
    }

    if(targetState <= 1)
    {
        p.State = 1;
        p.StateNPC = NPCID(itemId);
        SizeCheck(p);
        if(p.Immune < 30) p.Immune = 30;
        NewEffect(EFFID_SMOKE_S3, p.Location);
        MoreScore(6, p.Location);
        return 0;
    }
    p.StateNPC = NPCID(itemId);
    if(p.Mount == 0 && p.Character >= 3 && g_config.fix_player_grab_clip)
    {
        int bgt = p.GrabTime;
        p.GrabTime = 0;
        UnDuck(p);
        p.GrabTime = bgt;
    }
    if(!p.AquaticSwim && !p.Rolling)
        p.Frame = 1;

    if(isSmoke)
    {
        p.Effect = (PlayerEffect)(PLREFF_TURN_TO_STATE + targetState);
        p.Effect2 = 0;
        NewEffect(EFFID_SMOKE_S3, p.Location);
    }
    else
    {
        p.Effect = (PlayerEffect)(PLREFF_GROW_TO_STATE + targetState);
        p.Effect2 = 0;
    }
    MoreScore(6, p.Location);
    return 0;
}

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
    bool centered = (lua_gettop(L) >= 6 && !lua_isnil(L, 6)) ? (lua_toboolean(L, 6) != 0) : false;
    bool respawn = (lua_gettop(L) >= 5 && lua_isboolean(L, 5)) ? (lua_toboolean(L, 5) != 0) : false;
    int dir = -1;
    if(lua_gettop(L) >= 5 && lua_isnumber(L, 5)) dir = (int)lua_tointeger(L, 5);

    if(id < 1 || id > maxNPCType || numNPCs >= maxNPCs - 105) { lua_pushnil(L); return 1; }

    numNPCs++;
    int idx = numNPCs;
    NPC[idx] = NPC_t();
    auto& n = NPC[idx];
    n.Type = NPCID(id);
    n.DefaultType = respawn ? n.Type : NPCID_NULL;
    n.Location.Width = (num_t)NPCTraits[id].TWidth;
    n.Location.Height = (num_t)NPCTraits[id].THeight;
    if(centered)
    {
        x -= numToD(n.Location.Width) * 0.5;
        y -= numToD(n.Location.Height) * 0.5;
    }
    n.Location.X = dToNum(x);
    n.Location.Y = dToNum(y);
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
    s_npcMemExtra[idx].clear();
    s_npcFloatAi1.erase(idx);
    s_npcFloatAi2.erase(idx);
    s_npcChuckInit[idx] = false;
    s_npcInited[idx] = false;
    s_npcLastType[idx] = id;
    s_npcUid[idx] = ++s_nextNpcUid;
    s_uidToIdx[s_npcUid[idx]] = idx;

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
        if(NPC[i].Killed != 0 || NPC[i].Hidden) continue;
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
        if(NPC[i].Killed != 0 || NPC[i].Hidden) continue;
        if(aabbOverlap(box, NPC[i].Location))
        {
            pushNPC(L, i);
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static void registerNpcTable(lua_State* L, int id, int tblIdx, bool merge = false)
{
    if(tblIdx < 0) tblIdx = lua_gettop(L) + 1 + tblIdx;
    NpcCallbacks& cb = s_npcCallbacks[id];
    auto setIf = [&](const char* f1, const char* f2, int& outRef) {
        lua_getfield(L, tblIdx, f1);
        if(!lua_isfunction(L, -1) && f2)
        {
            lua_pop(L, 1);
            lua_getfield(L, tblIdx, f2);
        }
        if(lua_isfunction(L, -1))
        {
            refFree(L, outRef);
            outRef = refMake(L);
        }
        else
        {
            lua_pop(L, 1);
            if(!merge) refFree(L, outRef);
        }
    };
    setIf("onInit", "onInitNPC", cb.onInit);
    setIf("onTick", "onTickNPC", cb.onTick);
    setIf("onTickEnd", "onTickEndNPC", cb.onTickEnd);
    setIf("onTouch", "onTouchNPC", cb.onTouch);
    setIf("onHarm", "onHarmNPC", cb.onHarm);
    setIf("onKill", "onKillNPC", cb.onKill);
    setIf("onDraw", "onDrawNPC", cb.onDraw);
}

static int l_NPC_register(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    bool merge = (lua_gettop(L) >= 3) ? (lua_toboolean(L, 3) != 0) : true;
    registerNpcTable(L, id, 2, merge);
    return 0;
}

static int l_NPC_config(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    if(id < 1 || id > maxNPCType) return 0;
    auto& t = NPCTraits[id];
    NpcCallbacks& cb = s_npcCallbacks[id];

    auto getInt = [&](const char* k, auto& dst) {
        lua_getfield(L, 2, k);
        if(lua_isnumber(L, -1)) dst = static_cast<std::decay_t<decltype(dst)>>(lua_tointeger(L, -1));
        lua_pop(L, 1);
    };
    auto getBool = [&](const char* k, auto dstSetter) {
        lua_getfield(L, 2, k);
        if(!lua_isnil(L, -1)) dstSetter(lua_isnumber(L, -1) ? (lua_tonumber(L, -1) != 0.0) : (lua_toboolean(L, -1) != 0));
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

    bool luaHandlesSpd = cb.luaHandlesSpeed;
    lua_getfield(L, 2, "luahandlesspeed");
    if(!lua_isnil(L, -1)) luaHandlesSpd = lua_isnumber(L, -1) ? (lua_tonumber(L, -1) != 0.0) : (lua_toboolean(L, -1) != 0);
    lua_pop(L, 1);
    cb.luaHandlesSpeed = luaHandlesSpd;

    lua_getfield(L, 2, "speed");
    if(lua_isnumber(L, -1))
    {
        cb.hasSpeed = true;
        cb.speed = lua_tonumber(L, -1);
        if(!luaHandlesSpd)
            t.Speedvar = dToNumf(cb.speed);
    }
    lua_pop(L, 1);
    if(luaHandlesSpd)
        t.Speedvar = dToNumf(1.0);

    lua_getfield(L, 2, "speedvar");
    if(lua_isnumber(L, -1)) t.Speedvar = dToNumf(lua_tonumber(L, -1));
    lua_pop(L, 1);

    getBool("nogravity", [&](bool v){ t.NoGravity = v; });
    getBool("noblockcollision", [&](bool v){ t.NoClipping = v; });
    getBool("noclipping", [&](bool v){ t.NoClipping = v; });
    getBool("jumphurt", [&](bool v){ t.JumpHurt = v; });
    getBool("wonthurt", [&](bool v){ t.WontHurt = v; });
    getBool("nohurt", [&](bool v){ t.WontHurt = v; });
    getBool("isbonus", [&](bool v){ t.IsABonus = v; if(v) t.WontHurt = true; });
    getBool("powerup", [&](bool v){ cb.powerup = v; if(v) { t.IsABonus = true; t.WontHurt = true; } });
    getBool("isinteractable", [&](bool v){ cb.isInteractable = v; if(v) { t.WontHurt = true; if(id == 864 || id == 959 || id == 960 || id == 961) t.IsABonus = true; } });
    getBool("dontmove", [&](bool v){ cb.dontMove = v; });
    getBool("iswalker", [&](bool v){ cb.isWalker = v; });
    getBool("isstationary", [&](bool v){ if(v) { t.Speedvar = dToNumf(0.0); cb.isWalker = false; } });
    getBool("nofireball", [&](bool v){ t.NoFireBall = v; });
    getBool("noiceball", [&](bool v){ t.NoIceBall = v; });
    getBool("foreground", [&](bool v){ t.Foreground = v; });
    getBool("canwalkon", [&](bool v){ t.CanWalkOn = v; });
    getBool("isshell", [&](bool v){ t.IsAShell = v; });
    getBool("playerblocktop", [&](bool v){ t.CanWalkOn = v; });
    getBool("movesplayer", [&](bool v){ t.MovesPlayer = v; });
    getBool("playerblock", [&](bool v){ t.MovesPlayer = v; });
    getBool("npcblock", [&](bool v){ t.IsABlock = v; });
    getBool("grabbable", [&](bool v){ t.IsGrabbable = v; });
    getBool("grabside", [&](bool v){ t.IsGrabbable = v; });
    getBool("grabtop", [&](bool v){ t.GrabFromTop = v; });
    getBool("turnsatcliffs", [&](bool v){ t.TurnsAtCliffs = v; });
    getBool("cliffturn", [&](bool v){ t.TurnsAtCliffs = v; });
    return 0;
}

static int l_NPC_setHarmTypes(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    if(id < 1 || id > maxNPCType || !lua_istable(L, 2)) return 0;
    NpcCallbacks& cb = s_npcCallbacks[id];
    cb.hasHarmTypes = true;
    cb.canJumpHarm = cb.canProjHarm = cb.canProjUsedHarm = cb.canHeldHarm = cb.canTailHarm = cb.canSwordHarm = cb.canSpinHarm = cb.canBelowHarm = false;
    int len = (int)lua_objlen(L, 2);
    for(int i = 1; i <= len; ++i)
    {
        lua_rawgeti(L, 2, i);
        int ht = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);
        if(ht == 1) cb.canJumpHarm = true;
        else if(ht == 2) cb.canBelowHarm = true;
        else if(ht == 3) cb.canProjHarm = true;
        else if(ht == 4) cb.canProjUsedHarm = true;
        else if(ht == 5) cb.canHeldHarm = true;
        else if(ht == 8) cb.canSpinHarm = true;
        else if(ht == 7) cb.canTailHarm = true;
        else if(ht == 10 || ht == 11) cb.canSwordHarm = true;
    }
    return 0;
}

static int l_NPC_setUnhittable(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    if(id >= 1 && id <= maxNPCType) s_npcCallbacks[id].unhittable = true;
    return 0;
}

static int l_Block_call(lua_State* L)
{
    int idx = (lua_gettop(L) >= 2 && lua_isnumber(L, 2)) ? (int)lua_tointeger(L, 2) : 0;
    if(idx >= 1 && idx <= numBlock)
        pushBlock(L, idx);
    else
    {
        lua_newtable(L);
        lua_pushinteger(L, 0); lua_setfield(L, -2, "idx");
        lua_pushinteger(L, 0); lua_setfield(L, -2, "id");
        lua_pushboolean(L, 0); lua_setfield(L, -2, "isValid");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "x");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "y");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "width");
        lua_pushnumber(L, 0); lua_setfield(L, -2, "height");
    }
    return 1;
}

static int l_Block_get(lua_State* L)
{
    int filterId = (lua_gettop(L) >= 1 && lua_isnumber(L, 1)) ? (int)lua_tointeger(L, 1) : 0;
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numBlock; ++i)
    {
        if(Block[i].Hidden || Block[i].Invis || Block[i].Kill != 0 || (BlockNoClipping[Block[i].Type] && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type])) continue;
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
        if(Block[i].Hidden || Block[i].Invis || Block[i].Kill != 0 || (BlockNoClipping[Block[i].Type] && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type])) continue;
        if((BlockIsSizable[Block[i].Type] || BlockOnlyHitspot1[Block[i].Type]) && !BlockKills[Block[i].Type] && !BlockKills2[Block[i].Type]) continue;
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

static int extractImgId(lua_State* L, int idx)
{
    if(lua_isnumber(L, idx)) return (int)lua_tointeger(L, idx);
    if(lua_istable(L, idx))
    {
        lua_getfield(L, idx, "id");
        int res = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : 0;
        lua_pop(L, 1);
        return res;
    }
    return 0;
}

static int l_Graphics_loadImage(lua_State* L)
{
    if(lua_isnil(L, 1) || !lua_isstring(L, 1)) { lua_pushinteger(L, 0); return 1; }
    const char* name = lua_tostring(L, 1);
    auto it = s_imageCache.find(name);
    if(it != s_imageCache.end())
    {
        lua_pushinteger(L, it->second);
        return 1;
    }
    static std::unordered_set<std::string> s_imageMissCache;
    std::string missKey = g_dirCustom.getCurDir() + "|" + g_dirEpisode.getCurDir() + "|" + name;
    if(s_imageMissCache.find(missKey) != s_imageMissCache.end()) { lua_pushinteger(L, 0); return 1; }
    std::string p = resolveFileAny(name, true);
    if(p.empty()) p = resolveFileAny(std::string("powerups/") + name, true);
    if(p.empty()) p = resolveFileAny(std::string("graphics/") + name, true);
    if(p.empty()) p = resolveFileAny(std::string("graphics/npc/") + name, true);
    if(p.empty()) p = resolveFileAny(std::string("scripts/") + name, true);
    if(p.empty()) p = resolveFileAny(std::string("npcs/") + name, true);
    if(p.empty())
    {
        std::string sname = name;
        auto sl = sname.find_last_of('/');
        if(sl != std::string::npos)
        {
            std::string bn = sname.substr(sl + 1);
            p = resolveFileAny(bn, true);
            if(p.empty()) p = resolveFileAny(std::string("powerups/") + bn, true);
            if(p.empty()) p = resolveFileAny(std::string("graphics/powerups/") + bn, true);
            if(p.empty()) p = resolveFileAny(std::string("graphics/") + bn, true);
            if(p.empty()) p = resolveFileAny(std::string("AI/") + bn, true);
            if(p.empty()) p = resolveFileAny(std::string("npcs/AI/") + bn, true);
        }
    }
    if(p.empty())
    {
        std::string alt = name;
        if(alt.size() > 4 && alt.compare(alt.size() - 4, 4, ".png") == 0)
        {
            alt.replace(alt.size() - 4, 4, ".gif");
            p = resolveFileAny(alt, true);
            if(p.empty()) p = resolveFileAny(std::string("graphics/npc/") + alt, true);
        }
    }
    if(p.empty())
    {
        if(s_imageMissCache.size() > 2048) s_imageMissCache.clear();
        s_imageMissCache.insert(std::move(missKey));
        pLogWarning("[Lua] Image not found: %s", name);
        lua_pushinteger(L, 0);
        return 1;
    }
    s_images.push_back(std::make_unique<StdPicture>());
    XRender::lazyLoadPicture(*s_images.back(), p);
    int id = (int)s_images.size();
    s_imageCache[name] = id;
    lua_pushinteger(L, id);
    return 1;
}

static int l_Graphics_getImageSize(lua_State* L)
{
    int id = extractImgId(L, 1);
    if(id < 1 || id > (int)s_images.size()) { lua_pushinteger(L, 0); lua_pushinteger(L, 0); return 2; }
    lua_pushinteger(L, s_images[id - 1]->w);
    lua_pushinteger(L, s_images[id - 1]->h);
    return 2;
}

static void drawImageCommon(lua_State* L, bool sceneCoords)
{
    int id = extractImgId(L, 1);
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

static int l_Graphics_drawImageToSceneWP(lua_State* L)
{
    int id = extractImgId(L, 1);
    if(id < 1 || id > (int)s_images.size()) return 0;
    StdPicture& pic = *s_images[id - 1];
    if(!pic.inited) return 0;
    int top = lua_gettop(L);
    double x = luaL_checknumber(L, 2), y = luaL_checknumber(L, 3);
    int sx = 0, sy = 0, w = pic.w, h = pic.h;
    double alpha = 1.0;
    if(top == 5) alpha = lua_isnumber(L, 4) ? lua_tonumber(L, 4) : 1.0;
    else if(top >= 6)
    {
        sx = !lua_isnil(L, 4) ? (int)lua_tonumber(L, 4) : 0;
        sy = !lua_isnil(L, 5) ? (int)lua_tonumber(L, 5) : 0;
        w  = !lua_isnil(L, 6) ? (int)lua_tonumber(L, 6) : pic.w;
        h  = (top >= 7 && !lua_isnil(L, 7)) ? (int)lua_tonumber(L, 7) : pic.h;
        if(top >= 9 && lua_isnumber(L, 8)) alpha = lua_tonumber(L, 8);
    }
    int dx = num_t::floor(vScreen[1].CameraAddX() + dToNum(x));
    int dy = num_t::floor(vScreen[1].CameraAddY() + dToNum(y));
    uint8_t a = (uint8_t)std::max(0, std::min(255, (int)(alpha * 255.0)));
    XRender::renderTextureScaleEx(dx, dy, w, h, pic, sx, sy, w, h, 0, nullptr, X_FLIP_NONE, XTColor(255, 255, 255, a));
    return 0;
}

static int l_Graphics_drawBox(lua_State* L)
{
    if(lua_istable(L, 1))
    {
        double x = 0, y = 0, w = 0, h = 0, rot = 0;
        int sx = 0, sy = 0, sw = -1, sh = -1;
        bool centered = false, scene = false;
        int texId = 0;
        XTColor col(255, 255, 255, 255);

        lua_getfield(L, 1, "texture"); texId = extractImgId(L, -1); lua_pop(L, 1);
        auto getD = [&](const char* f, double defV) {
            lua_getfield(L, 1, f);
            double v = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : defV;
            lua_pop(L, 1);
            return v;
        };
        auto getB = [&](const char* f, bool defV) {
            lua_getfield(L, 1, f);
            bool v = !lua_isnil(L, -1) ? (lua_toboolean(L, -1) != 0) : defV;
            lua_pop(L, 1);
            return v;
        };

        x = getD("x", 0); y = getD("y", 0);
        w = getD("width", getD("w", 0));
        h = getD("height", getD("h", 0));
        sx = (int)getD("sourceX", 0); sy = (int)getD("sourceY", 0);
        sw = (int)getD("sourceWidth", -1); sh = (int)getD("sourceHeight", -1);
        rot = getD("rotation", 0);
        centered = getB("centered", false);
        scene = getB("sceneCoords", false);

        lua_getfield(L, 1, "uniforms");
        if(lua_istable(L, -1))
        {
            lua_getfield(L, -1, "iCol");
            if(lua_istable(L, -1))
            {
                auto gC = [&](const char* k, double d) {
                    lua_getfield(L, -1, k);
                    double res = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : d;
                    lua_pop(L, 1);
                    return res;
                };
                col.r = (uint8_t)std::max(0.0, std::min(255.0, gC("r", 1.0) * 255.0));
                col.g = (uint8_t)std::max(0.0, std::min(255.0, gC("g", 1.0) * 255.0));
                col.b = (uint8_t)std::max(0.0, std::min(255.0, gC("b", 1.0) * 255.0));
            }
            lua_pop(L, 1);
            lua_getfield(L, -1, "iAlpha");
            if(lua_isnumber(L, -1))
                col.a = (uint8_t)std::max(0.0, std::min(255.0, lua_tonumber(L, -1) * 255.0));
            lua_pop(L, 1);
        }
        lua_pop(L, 1);

        lua_getfield(L, 1, "color");
        if(lua_istable(L, -1))
        {
            auto gC = [&](const char* k, int idx, double d) {
                lua_getfield(L, -1, k);
                if(lua_isnumber(L, -1)) { double res = lua_tonumber(L, -1); lua_pop(L, 1); return res; }
                lua_pop(L, 1);
                lua_rawgeti(L, -1, idx);
                double res = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : d;
                lua_pop(L, 1);
                return res;
            };
            col = XTColor((uint8_t)std::max(0.0, std::min(255.0, gC("r", 1, 1.0) * 255.0)),
                          (uint8_t)std::max(0.0, std::min(255.0, gC("g", 2, 1.0) * 255.0)),
                          (uint8_t)std::max(0.0, std::min(255.0, gC("b", 3, 1.0) * 255.0)),
                          (uint8_t)std::max(0.0, std::min(255.0, gC("a", 4, 1.0) * 255.0)));
        }
        else if(lua_isnumber(L, -1))
            col = parseColor(L, -1);
        lua_pop(L, 1);

        if(scene)
        {
            x = numToD(vScreen[1].CameraAddX()) + x;
            y = numToD(vScreen[1].CameraAddY()) + y;
        }

        double prio = getD("priority", -25.0);
        if(texId >= 1 && texId <= (int)s_images.size() && s_images[texId - 1]->inited)
        {
            StdPicture& pic = *s_images[texId - 1];
            if(sw <= 0) sw = pic.w;
            if(sh <= 0) sh = pic.h;
            if(w == 0) w = sw;
            if(h == 0) h = sh;
            unsigned int flip = X_FLIP_NONE;
            if(w < 0) { w = -w; flip = 1; }
            if(centered) { x -= w * 0.5; y -= h * 0.5; }
            double rotNorm = rot;
            if(rotNorm >= 360.0 || rotNorm <= -360.0)
                rotNorm -= ((long long)(rotNorm / 360.0)) * 360.0;
            if(rotNorm < 0.0) rotNorm += 360.0;
            int16_t rotDeg = (int16_t)(rotNorm + 0.5);
            if(rotDeg >= 360) rotDeg -= 360;
            if(s_inPreDrawPlayer && prio >= -25.0)
            {
                DeferredDrawBox dd;
                dd.isTextured = true; dd.texId = texId;
                dd.x = (int)x; dd.y = (int)y; dd.w = (int)w; dd.h = (int)h;
                dd.sx = sx; dd.sy = sy; dd.sw = sw; dd.sh = sh;
                dd.rot = rotDeg; dd.flip = flip; dd.col = col;
                s_deferredDraws.push_back(dd);
            }
            else
                XRender::renderTextureScaleEx((int)x, (int)y, (int)w, (int)h, pic, sx, sy, sw, sh, rotDeg, nullptr, flip, col);
        }
        else
        {
            if(centered) { x -= w * 0.5; y -= h * 0.5; }
            if(s_inPreDrawPlayer && prio >= -25.0)
            {
                DeferredDrawBox dd;
                dd.isTextured = false;
                dd.x = (int)x; dd.y = (int)y; dd.w = (int)w; dd.h = (int)h; dd.col = col;
                s_deferredDraws.push_back(dd);
            }
            else
                XRender::renderRect((int)x, (int)y, (int)w, (int)h, col, true);
        }
        return 0;
    }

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

static int loadCustomSfx(const std::string& rawName)
{
    if(rawName.empty()) return 0;
    auto it = s_customSfxCache.find(rawName);
    if(it != s_customSfxCache.end()) return it->second;

    std::string p;
    static const char* exts[] = {"", ".ogg", ".wav", ".mp3"};
    for(const char* ext : exts)
    {
        std::string n = rawName + ext;
        p = resolveFileAny(n, true);
        if(p.empty()) p = resolveFileAny("powerups/" + n, true);
        if(p.empty()) p = resolveFileAny("npcs/" + n, true);
        if(p.empty()) p = resolveFileAny("scripts/" + n, true);
        if(p.empty()) p = resolveFileAny("scripts/npcs/" + n, true);
        if(p.empty()) p = resolveFileAny("sound/" + n, true);
        if(p.empty()) p = resolveFileAny("sounds/" + n, true);
        if(p.empty())
        {
            auto sl = n.find_last_of('/');
            if(sl != std::string::npos)
            {
                std::string bn = n.substr(sl + 1);
                p = resolveFileAny(bn, true);
                if(p.empty()) p = resolveFileAny("sound/" + bn, true);
                if(p.empty()) p = resolveFileAny("sounds/" + bn, true);
                if(p.empty()) p = resolveFileAny("powerups/" + bn, true);
                if(p.empty()) p = resolveFileAny("AI/" + bn, true);
                if(p.empty()) p = resolveFileAny("npcs/AI/" + bn, true);
            }
        }
        if(!p.empty()) break;
    }
    if(p.empty())
    {
        s_customSfxCache[rawName] = 0;
        return 0;
    }
    Mix_Chunk* chunk = Mix_LoadWAV(p.c_str());
    if(!chunk)
    {
        SDL_RWops* rw = Files::open_file(p, "rb");
        if(rw)
            chunk = Mix_LoadWAV_RW(rw, 1);
    }
    if(!chunk)
    {
        pLogWarning("[Lua] Mix_LoadWAV failed for %s: %s", p.c_str(), Mix_GetError());
        return 0;
    }
    s_customSfx.push_back({chunk});
    int id = (int)s_customSfx.size();
    s_customSfxCache[rawName] = id;
    return id;
}

static int l_SFX_stop_chan(lua_State* L)
{
    if(lua_istable(L, 1))
    {
        lua_getfield(L, 1, "_ch");
        int ch = lua_isnumber(L, -1) ? (int)lua_tointeger(L, -1) : -1;
        lua_pop(L, 1);
        lua_getfield(L, 1, "_tok");
        uint64_t tok = lua_isnumber(L, -1) ? (uint64_t)lua_tonumber(L, -1) : 0;
        lua_pop(L, 1);
        if(ch >= 0 && ch < MAX_SFX_CHANS && tok != 0 && s_chanToken[ch] == tok)
        {
            Mix_HaltChannel(ch);
            s_chanToken[ch] = 0;
        }
    }
    return 0;
}

static int l_SFX_open(lua_State* L)
{
    if(lua_isnil(L, 1) || !lua_isstring(L, 1)) { lua_newtable(L); lua_pushinteger(L, 0); lua_setfield(L, -2, "_customSfxId"); lua_pushinteger(L, 0); lua_setfield(L, -2, "id"); return 1; }
    const char* fn = lua_tostring(L, 1);
    int cid = loadCustomSfx(fn);
    lua_newtable(L);
    lua_pushinteger(L, cid); lua_setfield(L, -2, "_customSfxId");
    lua_pushinteger(L, -1); lua_setfield(L, -2, "id");
    lua_pushstring(L, fn); lua_setfield(L, -2, "path");
    return 1;
}

static int l_SFX_play(lua_State* L)
{
    if(lua_gettop(L) < 1 || lua_isnil(L, 1)) return 0;
    int id = 0;
    int customSfxId = 0;
    int loops = 0;
    int vol = 128;

    if(lua_isnumber(L, 1) || lua_isstring(L, 1))
    {
        if(lua_isnumber(L, 1))
            id = (int)lua_tointeger(L, 1);
        else
            customSfxId = loadCustomSfx(lua_tostring(L, 1));

        if(lua_gettop(L) >= 2 && lua_isnumber(L, 2))
        {
            double v = lua_tonumber(L, 2);
            vol = (v <= 1.0 && v >= 0.0) ? (int)(v * 128.0) : std::max(0, std::min(128, (int)v));
        }
        if(lua_gettop(L) >= 3 && lua_isnumber(L, 3))
        {
            int l = (int)lua_tointeger(L, 3);
            loops = (l <= 0) ? -1 : (l - 1);
        }
    }
    else if(lua_istable(L, 1))
    {
        lua_getfield(L, 1, "loops");
        if(lua_isnumber(L, -1)) loops = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);

        lua_getfield(L, 1, "volume");
        if(lua_isnumber(L, -1))
        {
            double v = lua_tonumber(L, -1);
            vol = (v <= 1.0 && v >= 0.0) ? (int)(v * 128.0) : (int)v;
        }
        lua_pop(L, 1);

        lua_getfield(L, 1, "_customSfxId");
        if(lua_isnumber(L, -1)) customSfxId = (int)lua_tointeger(L, -1);
        lua_pop(L, 1);

        if(customSfxId == 0)
        {
            lua_getfield(L, 1, "id");
            if(lua_isnumber(L, -1)) id = (int)lua_tointeger(L, -1);
            lua_pop(L, 1);
        }

        if(customSfxId == 0 && id <= 0)
        {
            lua_getfield(L, 1, "sound");
            if(lua_isnumber(L, -1)) id = (int)lua_tointeger(L, -1);
            else if(lua_isstring(L, -1)) customSfxId = loadCustomSfx(lua_tostring(L, -1));
            else if(lua_istable(L, -1))
            {
                lua_getfield(L, -1, "_customSfxId");
                if(lua_isnumber(L, -1)) customSfxId = (int)lua_tointeger(L, -1);
                lua_pop(L, 1);
                if(customSfxId == 0)
                {
                    lua_getfield(L, -1, "id");
                    if(lua_isnumber(L, -1)) id = (int)lua_tointeger(L, -1);
                    lua_pop(L, 1);
                }
                if(customSfxId == 0 && id <= 0)
                {
                    lua_getfield(L, -1, "path");
                    if(lua_isstring(L, -1)) customSfxId = loadCustomSfx(lua_tostring(L, -1));
                    lua_pop(L, 1);
                }
            }
            lua_pop(L, 1);
        }
    }

    int playedCh = -1;
    uint64_t tok = 0;
    if(customSfxId >= 1 && customSfxId <= (int)s_customSfx.size() && s_customSfx[customSfxId - 1].chunk)
    {
        int scaledVol = std::max(0, std::min(128, vol * (int)g_config.audio_sfx_volume / 100));
        playedCh = Mix_PlayChannelVol(-1, s_customSfx[customSfxId - 1].chunk, loops, scaledVol);
        if(playedCh >= 0 && playedCh < MAX_SFX_CHANS)
        {
            tok = ++s_nextChanToken;
            s_chanToken[playedCh] = tok;
        }
    }
    else if(id >= 1)
    {
        PlaySound(id, loops, vol);
    }

    lua_newtable(L);
    lua_pushinteger(L, playedCh); lua_setfield(L, -2, "_ch");
    lua_pushnumber(L, (double)tok); lua_setfield(L, -2, "_tok");
    lua_pushcfunction(L, l_SFX_stop_chan, "stop"); lua_setfield(L, -2, "stop");
    lua_pushcfunction(L, l_SFX_stop_chan, "pause"); lua_setfield(L, -2, "pause");
    return 1;
}

static std::string resolveEffectFile(const std::string& fn)
{
    std::string p = resolveFileAny(fn, true);
    if(p.empty()) p = resolveFileAny("effect/" + fn, true);
    if(p.empty()) p = resolveFileAny("effects/" + fn, true);
    if(p.empty()) p = resolveFileAny("graphics/effect/" + fn, true);
    if(p.empty()) p = resolveFileAny("config/effects/" + fn, true);
    if(p.empty()) p = resolveFileAny("../effect/" + fn, true);
    if(p.empty()) p = resolveFileAny("../effects/" + fn, true);
    if(p.empty()) p = resolveFileAny("../../config/effects/" + fn, true);
    if(p.empty()) p = resolveFileAny("effect/" + fn, true);
    if(p.empty()) p = resolveFileAny("worlds/effect/" + fn, true);
    if(p.empty()) p = resolveFileAny("worlds/effects/" + fn, true);
    return p;
}

static int l_Effect_getConfig(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    int frames = 1, framespeed = 4, variants = 1, lifetime = 65, xOff = 0, yOff = 0, framestyle = 0;
    std::string txtPath = resolveEffectFile("effect-" + std::to_string(id) + ".txt");
    if(!txtPath.empty())
    {
        Files::Data d = Files::load_file(txtPath);
        if(!d.empty())
        {
            const char* ptr = d.c_str();
            size_t len = d.size();
            size_t pos = 0;
            char line[256];
            while(pos < len)
            {
                size_t eol = pos;
                while(eol < len && ptr[eol] != '\n' && ptr[eol] != '\r') eol++;
                size_t lineLen = std::min((size_t)255, eol - pos);
                std::memcpy(line, ptr + pos, lineLen);
                line[lineLen] = '\0';
                pos = (eol < len && (ptr[eol] == '\r' || ptr[eol] == '\n')) ? eol + 1 : len;
                if(pos < len && ptr[pos-1] == '\r' && ptr[pos] == '\n') pos++;

                int val = 0;
                if(std::sscanf(line, " frames = %d", &val) == 1 && val >= 1) frames = val;
                else if(std::sscanf(line, " framespeed = %d", &val) == 1 && val >= 0) framespeed = val;
                else if(std::sscanf(line, " variants = %d", &val) == 1 && val >= 1) variants = val;
                else if(std::sscanf(line, " lifetime = %d", &val) == 1 && val >= 1) lifetime = val;
                else if(std::sscanf(line, " xOffset = %d", &val) == 1) xOff = val;
                else if(std::sscanf(line, " yOffset = %d", &val) == 1) yOff = val;
                else if(std::sscanf(line, " framestyle = %d", &val) == 1 && val >= 0) framestyle = val;
            }
        }
    }
    int imgW = 32, imgH = 32 * frames * variants * (framestyle == 1 ? 2 : 1);
    std::string pngPath = resolveEffectFile("effect-" + std::to_string(id) + ".png");
    if(!pngPath.empty())
    {
        Files::Data d = Files::load_file(pngPath);
        if(d.size() >= 24)
        {
            const unsigned char* b = reinterpret_cast<const unsigned char*>(d.c_str());
            if(b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G')
            {
                imgW = (int)((b[16] << 24) | (b[17] << 16) | (b[18] << 8) | b[19]);
                imgH = (int)((b[20] << 24) | (b[21] << 16) | (b[22] << 8) | b[23]);
            }
        }
    }
    int div = std::max(1, frames * variants * (framestyle == 1 ? 2 : 1));
    lua_newtable(L);
    lua_newtable(L);
    lua_pushinteger(L, imgW); lua_setfield(L, -2, "width");
    lua_pushinteger(L, std::max(1, imgH / div)); lua_setfield(L, -2, "height");
    lua_pushinteger(L, frames); lua_setfield(L, -2, "frames");
    lua_pushinteger(L, framespeed); lua_setfield(L, -2, "framespeed");
    lua_pushinteger(L, lifetime); lua_setfield(L, -2, "lifetime");
    lua_pushinteger(L, xOff); lua_setfield(L, -2, "xOffset");
    lua_pushinteger(L, yOff); lua_setfield(L, -2, "yOffset");
    lua_pushinteger(L, framestyle); lua_setfield(L, -2, "framestyle");
    lua_rawseti(L, -2, 1);
    return 1;
}

static int l_Effect_spawn(lua_State* L)
{
    int id = (int)luaL_checkinteger(L, 1);
    double x = 0, y = 0;
    if(lua_isnumber(L, 2))
    {
        x = lua_tonumber(L, 2);
        y = lua_tonumber(L, 3);
    }
    else
    {
        lua_getfield(L, 2, "x");
        if(lua_isnumber(L, -1)) x = lua_tonumber(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "y");
        if(lua_isnumber(L, -1)) y = lua_tonumber(L, -1);
        lua_pop(L, 1);
    }
    auto ensureEffFields = [&]() {
        lua_getfield(L, -1, "effects");
        if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_setfield(L, -2, "effects"); }
        else lua_pop(L, 1);
        lua_getfield(L, -1, "realignChildren");
        if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushcfunction(L, [](lua_State*) -> int { return 0; }, "realignChildren"); lua_setfield(L, -2, "realignChildren"); }
        else lua_pop(L, 1);
    };
    bool centered = (lua_isnumber(L, 2) && lua_gettop(L) >= 4 && lua_isboolean(L, 4) && lua_toboolean(L, 4) != 0);
    int variant = (lua_isnumber(L, 2) && lua_gettop(L) >= 4 && lua_isnumber(L, 4)) ? (int)lua_tointeger(L, 4) : 1;
    if(id > 150)
    {
        std::string pngPath = resolveEffectFile("effect-" + std::to_string(id) + ".png");
        if(!pngPath.empty())
        {
            int frames = 1, framespeed = 4, variants = 1, lifetime = 0, xOff = 0, yOff = 0, framestyle = 0;
            bool hasFrames = false, isFireballAI = false, isArcAI = false, centerAlign = false;
            double prio = -5.0, effGrav = -1.0, rotMin = 0.0, rotMax = 0.0, spdYMin = 0.0, spdYMax = 0.0;
            bool hasRot = false, hasSpdY = false, isDropAI = false;
            std::string txtPath = resolveEffectFile("effect-" + std::to_string(id) + ".txt");
            if(id == 262 && txtPath.empty()) { framestyle = 1; isArcAI = true; framespeed = 65; }
            if(!txtPath.empty())
            {
                Files::Data d = Files::load_file(txtPath);
                if(!d.empty())
                {
                    const char* ptr = d.c_str();
                    size_t len = d.size();
                    size_t pos = 0;
                    char line[256];
                    char sval[128];
                    double dval = 0.0;
                    while(pos < len)
                    {
                        size_t eol = pos;
                        while(eol < len && ptr[eol] != '\n' && ptr[eol] != '\r') eol++;
                        size_t lineLen = std::min((size_t)255, eol - pos);
                        std::memcpy(line, ptr + pos, lineLen);
                        line[lineLen] = '\0';
                        pos = (eol < len && (ptr[eol] == '\r' || ptr[eol] == '\n')) ? eol + 1 : len;
                        if(pos < len && ptr[pos-1] == '\r' && ptr[pos] == '\n') pos++;

                        int val = 0;
                        if(std::sscanf(line, " frames = %d", &val) == 1 && val >= 1) { frames = val; hasFrames = true; }
                        else if(std::sscanf(line, " framespeed = %d", &val) == 1 && val >= 0) framespeed = val;
                        else if(std::sscanf(line, " variants = %d", &val) == 1 && val >= 1) variants = val;
                        else if(std::sscanf(line, " lifetime = %d", &val) == 1 && val >= 1) lifetime = val;
                        else if(std::sscanf(line, " xOffset = %d", &val) == 1) xOff = val;
                        else if(std::sscanf(line, " yOffset = %d", &val) == 1) yOff = val;
                        else if(std::sscanf(line, " import = %127s", sval) == 1) {
                            if(std::strstr(sval, "AI_FIREBALL")) isFireballAI = true;
                            if(std::strstr(sval, "AI_ARC")) isArcAI = true;
                            if(std::strstr(sval, "AI_DROP")) isDropAI = true;
                        }
                        else if(std::sscanf(line, " framestyle = %d", &val) == 1 && val >= 0) framestyle = val;
                        else if(std::sscanf(line, " xAlign = %127s", sval) == 1) { if(std::strstr(sval, "CENTER") || std::strstr(sval, "center") || std::strstr(sval, "MID") || std::strstr(sval, "mid")) centerAlign = true; }
                        else if(std::sscanf(line, " gravity = %lf", &dval) == 1) { effGrav = dval; isArcAI = true; }
                        else if(std::sscanf(line, " rotation = %lf : %lf", &rotMin, &rotMax) == 2) { hasRot = true; }
                        else if(std::sscanf(line, " rotation = %lf", &rotMin) == 1) { rotMax = rotMin; hasRot = true; }
                        else if(std::sscanf(line, " speedY = %lf : %lf", &spdYMin, &spdYMax) == 2) { hasSpdY = true; }
                        else if(std::sscanf(line, " speedY = %lf", &spdYMin) == 1) { spdYMax = spdYMin; hasSpdY = true; }
                        else if(std::sscanf(line, " priority = %lf", &dval) == 1) prio = dval;
                        else if(std::sscanf(line, " priority = %127s", sval) == 1) { if(std::strstr(sval, "BACKGROUND")) prio = -65.0; else if(std::strstr(sval, "FOREGROUND")) prio = -1.0; }
                    }
                }
            }
            if(isDropAI)
            {
                if(lifetime <= 0) lifetime = 90;
                if(frames == 1) framespeed = lifetime;
            }
            if(frames == 1 && lifetime > 0) framespeed = lifetime;
            else if(isArcAI && frames == 1 && lifetime <= 0) framespeed = 65;
            if(variant < 1) variant = 1;
            if(variant > variants) variant = ((variant - 1) % variants) + 1;
            double rotSpd = hasRot ? (rotMin + (rotMax - rotMin) * ((double)(std::rand() % 1000) / 999.0)) : 0.0;
            double initSpdY = hasSpdY ? (spdYMin + (spdYMax - spdYMin) * ((double)(std::rand() % 1000) / 999.0)) : 0.0;
            lua_getglobal(L, "_XTechSpawnCustomEffect");
            if(lua_isfunction(L, -1))
            {
                lua_pushinteger(L, id); lua_pushnumber(L, x); lua_pushnumber(L, y);
                lua_pushinteger(L, frames); lua_pushinteger(L, framespeed); lua_pushboolean(L, centered ? 1 : 0);
                lua_pushinteger(L, variants); lua_pushinteger(L, variant);
                lua_pushnumber(L, prio); lua_pushboolean(L, isFireballAI ? 1 : 0); lua_pushboolean(L, hasFrames ? 1 : 0);
                lua_pushinteger(L, framestyle); lua_pushboolean(L, centerAlign ? 1 : 0); lua_pushboolean(L, isArcAI ? 1 : 0);
                lua_pushinteger(L, xOff); lua_pushinteger(L, yOff); lua_pushinteger(L, lifetime); lua_pushstring(L, pngPath.c_str());
                lua_pushboolean(L, isDropAI ? 1 : 0);
                lua_pushnumber(L, effGrav); lua_pushnumber(L, rotSpd); lua_pushboolean(L, hasSpdY ? 1 : 0); lua_pushnumber(L, initSpdY);
                if(lua_pcall(L, 23, 1, 0) != 0) lua_pop(L, 1);
                else if(lua_istable(L, -1)) { ensureEffFields(); return 1; }
                else lua_pop(L, 1);
                lua_newtable(L);
                lua_pushnumber(L, x); lua_setfield(L, -2, "x");
                lua_pushnumber(L, y); lua_setfield(L, -2, "y");
                lua_pushnumber(L, 16); lua_setfield(L, -2, "width");
                lua_pushnumber(L, 16); lua_setfield(L, -2, "height");
                lua_pushnumber(L, 0); lua_setfield(L, -2, "speedX");
                lua_pushnumber(L, 0); lua_setfield(L, -2, "speedY");
                ensureEffFields();
                return 1;
            }
            lua_pop(L, 1);
        }
    }
    if(id == 73 && numPlayers >= 1 && Player[1].Character != 5) id = 75;
    int safeId = (id >= 1 && id <= maxEffectType) ? id : 131;
    Location_t loc; loc.X = dToNum(x); loc.Y = dToNum(y);
    NewEffect(static_cast<decltype(EFFID_SMOKE_S5)>(safeId), loc);
    lua_newtable(L);
    lua_pushnumber(L, x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, y); lua_setfield(L, -2, "y");
    lua_pushnumber(L, 16); lua_setfield(L, -2, "width");
    lua_pushnumber(L, 16); lua_setfield(L, -2, "height");
    lua_pushnumber(L, 0); lua_setfield(L, -2, "speedX");
    lua_pushnumber(L, 0); lua_setfield(L, -2, "speedY");
    ensureEffFields();
    return 1;
}


static int l_Effect_count(lua_State* L)
{
    lua_pushinteger(L, numEffects);
    return 1;
}

static int l_Liquid_getIntersecting(lua_State* L)
{
    double x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2);
    double x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
    Location_t box; box.X = dToNum(x1); box.Y = dToNum(y1); box.Width = dToNum(x2 - x1); box.Height = dToNum(y2 - y1);
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numWater; ++i)
    {
        if(Water[i].Hidden) continue;
        Location_t wl;
        wl.X = Water[i].Location.X; wl.Y = Water[i].Location.Y;
        wl.Width = Water[i].Location.Width; wl.Height = Water[i].Location.Height;
        if(aabbOverlap(box, wl))
        {
            lua_newtable(L);
            lua_pushnumber(L, numToD(wl.X)); lua_setfield(L, -2, "x");
            lua_pushnumber(L, numToD(wl.Y)); lua_setfield(L, -2, "y");
            lua_pushnumber(L, numToD(wl.Width)); lua_setfield(L, -2, "width");
            lua_pushnumber(L, numToD(wl.Height)); lua_setfield(L, -2, "height");
            lua_pushboolean(L, (int)Water[i].Type == PHYSID_QUICKSAND ? 1 : 0); lua_setfield(L, -2, "isQuicksand");
            lua_newtable(L); lua_pushboolean(L, 0); lua_setfield(L, -2, "isHidden"); lua_setfield(L, -2, "layer");
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static int l_Section_index(lua_State* L)
{
    lua_getfield(L, 1, "idx");
    int idx = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    if(idx < 0 || idx > maxSections) { lua_pushnil(L); return 1; }
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "isUnderwater") == 0) lua_pushboolean(L, UnderWater[idx] ? 1 : 0);
    else if(strcmp(k, "noTurnBack") == 0) lua_pushboolean(L, NoTurnBack[idx] ? 1 : 0);
    else if(strcmp(k, "weather") == 0) lua_pushinteger(L, SectionWeather[idx]);
    else if(strcmp(k, "boundary") == 0)
    {
        lua_newtable(L);
        lua_pushnumber(L, numToD(level[idx].X)); lua_setfield(L, -2, "left");
        lua_pushnumber(L, numToD(level[idx].Y)); lua_setfield(L, -2, "top");
        lua_pushnumber(L, numToD(level[idx].X + level[idx].Width)); lua_setfield(L, -2, "right");
        lua_pushnumber(L, numToD(level[idx].Y + level[idx].Height)); lua_setfield(L, -2, "bottom");
    }
    else lua_pushnil(L);
    return 1;
}

static int l_Section_newindex(lua_State* L)
{
    lua_getfield(L, 1, "idx");
    int idx = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    if(idx < 0 || idx > maxSections) return 0;
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "isUnderwater") == 0) UnderWater[idx] = (lua_toboolean(L, 3) != 0);
    else if(strcmp(k, "noTurnBack") == 0) NoTurnBack[idx] = (lua_toboolean(L, 3) != 0);
    else if(strcmp(k, "weather") == 0) { int w = (int)lua_tointeger(L, 3); SectionWeather[idx] = (w >= 0 && w <= 11) ? w : 0; }
    return 0;
}

static int pushSectionProxy(lua_State* L, int idx)
{
    if(idx < 0) idx = 0;
    if(idx > maxSections) idx = maxSections;
    lua_newtable(L);
    lua_pushinteger(L, idx); lua_setfield(L, -2, "idx");
    luaL_getmetatable(L, "XTechSection");
    lua_setmetatable(L, -2);
    return 1;
}

static int l_Section_get(lua_State* L)
{
    if(lua_gettop(L) >= 1 && lua_isnumber(L, 1))
        return pushSectionProxy(L, (int)lua_tointeger(L, 1));
    lua_newtable(L);
    for(int i = 0; i <= maxSections; ++i)
    {
        pushSectionProxy(L, i);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

static int l_BGO_getIntersecting(lua_State* L)
{
    double x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2);
    double x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
    Location_t box; box.X = dToNum(x1); box.Y = dToNum(y1); box.Width = dToNum(x2 - x1); box.Height = dToNum(y2 - y1);
    lua_newtable(L);
    int out = 1;
    for(int i = 1; i <= numBackground; ++i)
    {
        const auto& b = Background[i];
        if(b.Hidden) continue;
        Location_t bl;
        bl.X = b.Location.X; bl.Y = b.Location.Y;
        bl.Width = dToNum((double)(BackgroundWidth[b.Type] > 0 ? BackgroundWidth[b.Type] : 32));
        bl.Height = dToNum((double)(BackgroundHeight[b.Type] > 0 ? BackgroundHeight[b.Type] : 32));
        if(aabbOverlap(box, bl))
        {
            lua_newtable(L);
            lua_pushinteger(L, i); lua_setfield(L, -2, "idx");
            lua_pushinteger(L, (int)b.Type); lua_setfield(L, -2, "id");
            lua_pushnumber(L, numToD(bl.X)); lua_setfield(L, -2, "x");
            lua_pushnumber(L, numToD(bl.Y)); lua_setfield(L, -2, "y");
            lua_pushnumber(L, numToD(bl.Width)); lua_setfield(L, -2, "width");
            lua_pushnumber(L, numToD(bl.Height)); lua_setfield(L, -2, "height");
            lua_getfield(L, LUA_REGISTRYINDEX, "_XTechBgoData");
            if(lua_isnil(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_setfield(L, LUA_REGISTRYINDEX, "_XTechBgoData"); }
            lua_rawgeti(L, -1, i);
            if(!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lua_rawseti(L, -3, i); }
            lua_remove(L, -2);
            lua_setfield(L, -2, "data");
            lua_rawseti(L, -2, out++);
        }
    }
    return 1;
}

static int l_Misc_log(lua_State* L)
{
    const char* s = luaL_checkstring(L, 1);
    pLogDebug("[Lua] %s", s);
    return 0;
}

static int l_Misc_givePoints(lua_State* L)
{
    int pts = (int)luaL_checkinteger(L, 1);
    Location_t loc;
    if(lua_istable(L, 2))
    {
        lua_getfield(L, 2, "x"); if(lua_isnumber(L, -1)) loc.X = dToNum(lua_tonumber(L, -1)); lua_pop(L, 1);
        lua_getfield(L, 2, "y"); if(lua_isnumber(L, -1)) loc.Y = dToNum(lua_tonumber(L, -1)); lua_pop(L, 1);
    }
    MoreScore(pts, loc);
    return 0;
}

static std::unordered_map<unsigned long, double> s_globalMemExtra;
static int l_global_mem(lua_State* L)
{
    unsigned long addr = (unsigned long)luaL_checkinteger(L, 1);
    bool isSet = (lua_gettop(L) >= 3 && !lua_isnil(L, 3));
    double inVal = isSet ? (lua_isboolean(L, 3) ? (lua_toboolean(L, 3) ? 1.0 : 0.0) : lua_tonumber(L, 3)) : 0.0;
    if(addr == 0x00B2C5A8UL) { if(isSet) Coins = (int)inVal; lua_pushnumber(L, (double)Coins); return 1; }
    if(addr == 0x00B2C5ACUL) { if(isSet) Lives = (int)inVal; lua_pushnumber(L, (double)Lives); return 1; }
    if(addr == 0x00B2C85CUL) { if(isSet) s_globalMemExtra[addr] = inVal; double v = s_globalMemExtra.count(addr) ? s_globalMemExtra[addr] : 30.0; lua_pushnumber(L, v); return 1; }
    if(addr == 0x00B2C860UL) { if(isSet) Physics.NPCShellSpeed = dToNum(inVal); lua_pushnumber(L, numToD(Physics.NPCShellSpeed)); return 1; }
    if(addr == 0x00B2C864UL) { if(isSet) Physics.NPCShellSpeedY = dToNum(inVal); lua_pushnumber(L, numToD(Physics.NPCShellSpeedY)); return 1; }
    if(isSet) s_globalMemExtra[addr] = inVal;
    lua_pushnumber(L, s_globalMemExtra[addr]);
    return 1;
}

static int l_Misc_resolveFile(lua_State* L)
{
    if(lua_isnil(L, 1) || !lua_isstring(L, 1)) { lua_pushnil(L); return 1; }
    const char* s = lua_tostring(L, 1);
    std::string p = resolveFileAny(s, true);
    if(p.empty()) lua_pushnil(L);
    else lua_pushstring(L, p.c_str());
    return 1;
}
static int l_Misc_inEditor(lua_State* L) { lua_pushboolean(L, 0); return 1; }
static int l_Misc_warn(lua_State* L) { const char* m = lua_isstring(L, 1) ? lua_tostring(L, 1) : ""; pLogWarning("[Lua warn] %s", m); return 0; }
static int l_Inventory_add(lua_State* L)
{
    int npcId = (int)luaL_checkinteger(L, 1);
    if(npcId >= 1 && npcId <= maxNPCType)
    {
        if(s_smb3Inventory.size() < 48)
            s_smb3Inventory.push_back(npcId);
        saveCustomPowerupsToDisk();
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}
static int l_Inventory_get(lua_State* L)
{
    lua_newtable(L);
    for(size_t i = 0; i < s_smb3Inventory.size(); ++i)
    {
        lua_pushinteger(L, s_smb3Inventory[i]);
        lua_rawseti(L, -2, (int)i + 1);
    }
    return 1;
}
static int l_Inventory_clear(lua_State* L)
{
    (void)L;
    s_smb3Inventory.clear();
    s_worldInvCursor = 0;
    s_worldInvScroll = 0;
    saveCustomPowerupsToDisk();
    return 0;
}
static int l_Inventory_count(lua_State* L)
{
    lua_pushinteger(L, (int)s_smb3Inventory.size());
    return 1;
}
static int l_Audio_getSfxMuted(lua_State* L) { lua_pushboolean(L, Sound_GetLuaMuted((int)lua_tointeger(L, 1)) ? 1 : 0); return 1; }
static int l_Audio_setSfxMuted(lua_State* L) { Sound_SetLuaMuted((int)lua_tointeger(L, 1), lua_toboolean(L, 2) != 0); return 0; }
static int l_Player_getIntersecting(lua_State* L)
{
    double x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2), x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
    if(x1 > x2) std::swap(x1, x2);
    if(y1 > y2) std::swap(y1, y2);
    lua_newtable(L);
    int n = 1;
    for(int i = 1; i <= numPlayers; ++i)
    {
        const auto& pl = Player[i];
        if(pl.Dead || pl.TimeToLive > 0) continue;
        double px = numToD(pl.Location.X), py = numToD(pl.Location.Y), pw = numToD(pl.Location.Width), ph = numToD(pl.Location.Height);
        if(px < x2 && px + pw > x1 && py < y2 && py + ph > y1) { pushPlayer(L, i); lua_rawseti(L, -2, n++); }
    }
    return 1;
}
static int l_Effect_getIntersecting(lua_State* L) { lua_newtable(L); return 1; }
static int l_Graphics_getPlayerRenderInfo(lua_State* L)
{
    int plrIdx = lua_isnumber(L, 1) ? (int)lua_tointeger(L, 1) : 1;
    if(plrIdx < 1 || plrIdx > numPlayers) { lua_pushinteger(L, 0); return 1; }
    const auto& p = Player[plrIdx];
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    int texId = s_customPowerupTexId[slot];
    if(texId < 1 || texId > (int)s_images.size() || !s_images[texId - 1]->inited) { lua_pushinteger(L, 0); return 1; }
    int frame = lua_isnumber(L, 2) ? (int)lua_tointeger(L, 2) : (int)p.Frame;
    int dir = lua_isnumber(L, 3) ? (int)lua_tointeger(L, 3) : (int)p.Direction;
    if(dir == 0) dir = 1;
    int cell = frame * dir + 49;
    if(cell < 0) cell = 0;
    if(cell > 99) cell = 99;
    int col = cell / 10, row = cell % 10;
    int offX = -38, offY = -46;
    int iniId = s_customPowerupIniId[slot];
    if(iniId >= 1 && iniId <= (int)s_playerCalibs.size())
    {
        const auto& cal = s_playerCalibs[iniId - 1];
        auto it = cal.frames.find(col * 10 + row);
        if(it != cal.frames.end() && it->second.valid)
        {
            offX = -it->second.offX;
            int standH = (cal.height > 0 ? cal.height : 60);
            bool useDuckH = p.Duck || (it->second.duck && cal.height_duck > 0 && (it->second.offY + standH) > 95);
            int frameH = useDuckH ? (cal.height_duck > 0 ? cal.height_duck : 30) : standH;
            offY = (int)numToD(p.Location.Height) - (it->second.offY + frameH);
        }
    }
    lua_pushinteger(L, texId);
    lua_pushinteger(L, col * 100);
    lua_pushinteger(L, row * 100);
    lua_pushinteger(L, offX);
    lua_pushinteger(L, offY);
    lua_pushnumber(L, numToD(p.Location.Width));
    lua_pushnumber(L, numToD(p.Location.Height));
    return 7;
}



static int l_camera_index(lua_State* L)
{
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "x") == 0) lua_pushnumber(L, -numToD(vScreen[1].X));
    else if(strcmp(k, "y") == 0) lua_pushnumber(L, -numToD(vScreen[1].Y));
    else if(strcmp(k, "width") == 0) lua_pushnumber(L, numToD(vScreen[1].Width));
    else if(strcmp(k, "height") == 0) lua_pushnumber(L, numToD(vScreen[1].Height));
    else if(strcmp(k, "renderX") == 0 || strcmp(k, "renderY") == 0) lua_pushnumber(L, 0);
    else lua_pushnil(L);
    return 1;
}
static int l_camera_newindex(lua_State* L)
{
    const char* k = luaL_checkstring(L, 2);
    if(strcmp(k, "x") == 0) vScreen[1].X = dToNum(-lua_tonumber(L, 3));
    else if(strcmp(k, "y") == 0) vScreen[1].Y = dToNum(-lua_tonumber(L, 3));
    return 0;
}

static int l_Camera_get(lua_State* L)
{
    if(luaL_newmetatable(L, "XTechCamera"))
    {
        regFn(L, "__index", l_camera_index);
        regFn(L, "__newindex", l_camera_newindex);
    }
    lua_pop(L, 1);
    lua_newtable(L);
    lua_newtable(L);
    luaL_getmetatable(L, "XTechCamera");
    lua_setmetatable(L, -2);
    lua_rawseti(L, -2, 1);
    luaL_getmetatable(L, "XTechCamera");
    lua_setmetatable(L, -2);
    return 1;
}

static int l_lunatime_tick(lua_State* L)
{
    lua_pushnumber(L, (double)s_tickCount);
    return 1;
}

static int l_lunatime_time(lua_State* L)
{
    lua_pushnumber(L, (double)s_tickCount / 65.0);
    return 1;
}

// ---- Real SMBX2 require() loader ----
static int l_require(lua_State* L)
{
    const char* rawName = luaL_checkstring(L, 1);
    std::string modName(rawName);
    for(char& c : modName) if(c == '\\') c = '/';

    // Optional gameplay libs wrapped in pcall() should fail cleanly so 'not GP' stays true!
    if(modName == "GroundPound" || modName == "anotherwalljump" || modName == "aw")
    {
        lua_pushstring(L, "optional module not installed");
        lua_error(L);
        return 0;
    }

    if(modName == "rng" || modName == "RNG") { lua_getglobal(L, "RNG"); return 1; }

    bool forceBuiltin = (modName == "customPowerups" || modName == "customPowerup" ||
                         modName == "vectr" || modName == "npcs/ai/smallswitch" || modName == "npcs/AI/smallswitch" ||
                         modName == "npcManager" || modName == "colliders" || modName == "imagic" ||
                         modName == "routine" || modName == "vector" ||
                         modName == "ext/easing" || modName == "easing" ||
                         modName == "npcs/AI/starman" ||
                         modName == "npcs/ai/starcoin" || modName == "npcs/AI/starcoin" ||
                         modName == "playerManager" || modName == "npcs/AI/goalTape" ||
                         modName == "blocks/ai/clearpipe" || modName == "blocks/AI/clearpipe" || modName == "npcs/AI/clearpipeNPC" || modName == "npcs/ai/clearpipeNPC" || modName == "characters/klonoa" || modName == "smb3map" || modName == "AI/mapitem");

    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechLoaded");
    if(lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "_XTechLoaded");
    }

    if(forceBuiltin)
    {
        lua_getfield(L, -1, modName.c_str());
        if(!lua_isnil(L, -1))
        {
            lua_remove(L, -2);
            return 1;
        }
        lua_pop(L, 1);
    }

    std::string found;
    if(!forceBuiltin)
    {
        found = resolveFileAny(modName + ".luau", false);
        if(found.empty()) found = resolveFileAny(modName + ".lua", false);
        if(found.empty()) found = resolveFileAny(modName, false);
    }

    if(found.empty())
    {
        lua_getfield(L, -1, modName.c_str());
        if(!lua_isnil(L, -1))
        {
            lua_remove(L, -2);
            return 1;
        }
        lua_pop(L, 1);
        auto sl = modName.find_last_of('/');
        std::string base = (sl != std::string::npos) ? modName.substr(sl + 1) : "";
        if(!base.empty())
        {
            found = resolveFileAny(base + ".luau", false);
            if(found.empty()) found = resolveFileAny(base + ".lua", false);
        }
        if(found.empty()) found = resolveFileAny(modName + ".luau", true);
        if(found.empty()) found = resolveFileAny(modName + ".lua", true);
        if(found.empty()) found = resolveFileAny("scripts/" + modName + ".luau", true);
        if(found.empty()) found = resolveFileAny("scripts/" + modName + ".lua", true);
        if(found.empty()) found = resolveFileAny(modName, true);
        if(found.empty() && !base.empty())
        {
            found = resolveFileAny(base + ".luau", true);
            if(found.empty()) found = resolveFileAny(base + ".lua", true);
        }
    }

    if(found.empty())
    {
        if(modName == "particles")
        {
            lua_getglobal(L, "Particles");
            if(!lua_isnil(L, -1))
            {
                lua_pushvalue(L, -1);
                lua_setfield(L, -3, modName.c_str());
                lua_remove(L, -2);
                return 1;
            }
            lua_pop(L, 1);
        }
        const char* dummyCode = "local d = {}; local mt = { __index = function() return d end, __call = function() return 0 end }; return setmetatable(d, mt)";
        size_t mbc = 0;
        char* mbcData = luau_compile(dummyCode, strlen(dummyCode), nullptr, &mbc);
        if(mbcData)
        {
            if(luau_load(L, "dummy_mod", mbcData, mbc, 0) != 0 || lua_pcall(L, 0, 1, 0) != 0)
            {
                lua_pop(L, 1);
                lua_newtable(L);
            }
            free(mbcData);
        }
        else
            lua_newtable(L);

        lua_pushvalue(L, -1);
        lua_setfield(L, -3, modName.c_str());
        lua_remove(L, -2);
        return 1;
    }

    if(!compileAndPushChunk(L, found, modName.c_str()))
    {
        lua_pop(L, 1);
        lua_pushstring(L, fmt::sprintf_ne("error compiling module '%s'", modName.c_str()).c_str());
        lua_error(L);
        return 0;
    }

    if(lua_pcall(L, 0, 1, 0) != 0)
    {
        std::string err = lua_tostring(L, -1) ? lua_tostring(L, -1) : "error loading module";
        lua_pop(L, 2); // err + _XTechLoaded
        lua_pushstring(L, err.c_str());
        lua_error(L);
        return 0;
    }

    if(lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    // Stack: _XTechLoaded, result
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, modName.c_str());
    lua_remove(L, -2);
    if(lua_istable(L, -1))
    {
        lua_getglobal(L, "_XTechSkipInitAPI");
        bool skipInit = (lua_toboolean(L, -1) != 0);
        lua_pop(L, 1);
        if(!skipInit)
        {
            lua_getfield(L, -1, "onInitAPI");
            if(lua_isfunction(L, -1))
            {
                if(lua_pcall(L, 0, 0, 0) != 0)
                    reportError(L, modName.c_str());
            }
            else
                lua_pop(L, 1);
        }
    }
    return 1;
}

static void runLuaSnippet(lua_State* L, const char* name, const char* code)
{
    static std::unordered_map<const char*, std::string> s_snippetBytecode;
    auto it = s_snippetBytecode.find(code);
    if(it == s_snippetBytecode.end()) {
        size_t sbc = 0; char* bc = luau_compile(code, strlen(code), nullptr, &sbc);
        if(!bc) return;
        std::string compiled(bc, sbc); free(bc);
        it = s_snippetBytecode.emplace(code, std::move(compiled)).first;
    }
    if(luau_load(L, name, it->second.data(), it->second.size(), 0) == 0) {
        if(lua_pcall(L, 0, 0, 0) != 0) reportError(L, name);
    } else reportError(L, name);
}

static void registerAPI(lua_State* L)
{
    // Metatables
    luaL_newmetatable(L, "XTechPlayerKeys");
    regFn(L, "__index", l_plrkeys_index);
    regFn(L, "__newindex", l_plrkeys_newindex);
    lua_pop(L, 1);

    luaL_newmetatable(L, "XTechPlayerRawKeys");
    regFn(L, "__index", l_plrrawkeys_index);
    regFn(L, "__newindex", l_plrrawkeys_newindex);
    lua_pop(L, 1);

    luaL_newmetatable(L, "XTechPlayer");
    regFn(L, "__index", l_plr_index);
    regFn(L, "__eq", l_plr_eq);
    regFn(L, "__newindex", l_plr_newindex);
    lua_pushstring(L, "Player"); lua_setfield(L, -2, "__type");
    lua_pop(L, 1);

    luaL_newmetatable(L, "XTechNPC");
    regFn(L, "__index", l_npc_index);
    regFn(L, "__eq", l_npc_eq);
    regFn(L, "__newindex", l_npc_newindex);
    lua_pushstring(L, "NPC"); lua_setfield(L, -2, "__type");
    lua_pop(L, 1);

    luaL_newmetatable(L, "XTechPlayerSettings");
    regFn(L, "__index", l_PlayerSettings_index);
    regFn(L, "__newindex", l_PlayerSettings_newindex);
    lua_pop(L, 1);

    lua_newtable(L);
    regFn(L, "get", l_PlayerSettings_get);
    lua_setglobal(L, "PlayerSettings");

    luaL_newmetatable(L, "XTechBlock");
    regFn(L, "__index", l_blk_index);
    regFn(L, "__newindex", l_blk_newindex);
    lua_pop(L, 1);

    // Player global + player shortcut
    lua_newtable(L);
    regFn(L, "get", l_Player_get);
    regFn(L, "playTransform", l_Player_playTransform);
    regFn(L, "getIntersecting", l_Player_getIntersecting);
    lua_newtable(L);
    regFn(L, "__call", l_Player_call);
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Player");

    pushPlayer(L, 1);
    lua_setglobal(L, "player");

    // NPC namespace
    lua_newtable(L);
    regFn(L, "spawn", l_NPC_spawn);
    regFn(L, "get", l_NPC_get);
    regFn(L, "getIntersecting", l_NPC_getIntersecting);
    regFn(L, "register", l_NPC_register);
    regFn(L, "config", l_NPC_config);
    regFn(L, "setHarmTypes", l_NPC_setHarmTypes);
    regFn(L, "setUnhittable", l_NPC_setUnhittable);
    lua_setglobal(L, "NPC");

    // Block namespace
    lua_newtable(L);
    regFn(L, "get", l_Block_get);
    regFn(L, "getIntersecting", l_Block_getIntersecting);
    regFn(L, "spawn", l_Block_spawn);
    lua_newtable(L);
    regFn(L, "__call", l_Block_call);
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Block");

    // Text
    lua_newtable(L);
    regFn(L, "print", l_Text_print);
    regFn(L, "printWP", l_Text_print);
    lua_setglobal(L, "Text");

    // Graphics
    lua_newtable(L);
    regFn(L, "loadImage", l_Graphics_loadImage);
    regFn(L, "loadImageResolved", l_Graphics_loadImage);
    regFn(L, "getImageSize", l_Graphics_getImageSize);
    regFn(L, "drawImage", l_Graphics_drawImage);
    regFn(L, "drawImageWP", l_Graphics_drawImage);
    regFn(L, "drawImageToScene", l_Graphics_drawImageToScene);
    regFn(L, "drawImageToSceneWP", l_Graphics_drawImageToSceneWP);
    regFn(L, "drawBox", l_Graphics_drawBox);
    regFn(L, "loadPlayerIni", l_Graphics_loadPlayerIni);
    regFn(L, "_getPlayerRenderInfo", l_Graphics_getPlayerRenderInfo);
    lua_setglobal(L, "Graphics");

    // SFX, Effect, Misc, Camera, lunatime
    lua_newtable(L); regFn(L, "play", l_SFX_play); regFn(L, "open", l_SFX_open); regFn(L, "create", l_SFX_play); lua_setglobal(L, "SFX");
    lua_newtable(L); regFn(L, "spawn", l_Effect_spawn); regFn(L, "count", l_Effect_count); regFn(L, "getIntersecting", l_Effect_getIntersecting); regFn(L, "_getConfig", l_Effect_getConfig); lua_setglobal(L, "Effect");
    lua_getglobal(L, "Effect"); lua_setglobal(L, "Animation");
    lua_pushcfunction(L, l_global_mem, "mem"); lua_setglobal(L, "mem");
    lua_pushcfunction(L, l_Audio_getSfxMuted, "_XTechGetSfxMuted"); lua_setglobal(L, "_XTechGetSfxMuted");
    lua_pushcfunction(L, l_Audio_setSfxMuted, "_XTechSetSfxMuted"); lua_setglobal(L, "_XTechSetSfxMuted");

    lua_newtable(L);
    regFn(L, "log", l_Misc_log);
    regFn(L, "resolveFile", l_Misc_resolveFile);
    regFn(L, "resolveGraphicsFile", l_Misc_resolveFile);
    regFn(L, "inEditor", l_Misc_inEditor);
    regFn(L, "warn", l_Misc_warn);
    regFn(L, "givePoints", l_Misc_givePoints);
    regFn(L, "addInventoryItem", l_Inventory_add);
    lua_setglobal(L, "Misc");

    lua_newtable(L);
    regFn(L, "add", l_Inventory_add);
    regFn(L, "get", l_Inventory_get);
    regFn(L, "clear", l_Inventory_clear);
    regFn(L, "count", l_Inventory_count);
    lua_setglobal(L, "Inventory");

    lua_newtable(L); regFn(L, "getIntersecting", l_Liquid_getIntersecting); lua_setglobal(L, "Liquid");
    if(luaL_newmetatable(L, "XTechSection"))
    {
        regFn(L, "__index", l_Section_index);
        regFn(L, "__newindex", l_Section_newindex);
    }
    lua_pop(L, 1);
    lua_newtable(L);
    regFn(L, "get", l_Section_get);
    lua_newtable(L);
    lua_pushcfunction(L, [](lua_State* LL) -> int {
        int idx = lua_isnumber(LL, 2) ? (int)lua_tointeger(LL, 2) : 0;
        return pushSectionProxy(LL, idx);
    }, "Section_call");
    lua_setfield(L, -2, "__call");
    lua_pushcfunction(L, [](lua_State* LL) -> int {
        if(lua_isnumber(LL, 2)) return pushSectionProxy(LL, (int)lua_tointeger(LL, 2));
        lua_rawget(LL, 1);
        return 1;
    }, "Section_index");
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Section");
    lua_newtable(L); regFn(L, "getIntersecting", l_BGO_getIntersecting); lua_setglobal(L, "BGO");
    lua_newtable(L); regFn(L, "get", l_Camera_get); lua_newtable(L); regFn(L, "__call", [](lua_State* LL)->int{ return l_Camera_get(LL); }); lua_setmetatable(L, -2); lua_setglobal(L, "Camera");
    lua_newtable(L); lua_newtable(L); regFn(L, "__index", l_camera_index); regFn(L, "__newindex", l_camera_newindex); lua_setmetatable(L, -2); lua_setglobal(L, "camera");

    lua_newtable(L);
    regFn(L, "tick", l_lunatime_tick);
    regFn(L, "time", l_lunatime_time);
    lua_setglobal(L, "lunatime");

    // Defines proxy
    lua_newtable(L);
    lua_newtable(L);
    regFn(L, "__index", l_Defines_index);
    regFn(L, "__newindex", l_Defines_newindex);
    lua_setmetatable(L, -2);
    lua_setglobal(L, "Defines");

    // require()
    lua_pushinteger(L, (int)PLR_STATE_TINY); lua_setglobal(L, "XTECH_STATE_TINY");
    lua_pushinteger(L, (int)PLR_STATE_AQUATIC); lua_setglobal(L, "XTECH_STATE_AQUATIC");
    lua_pushinteger(L, (int)PLR_STATE_POLAR); lua_setglobal(L, "XTECH_STATE_POLAR");
    lua_pushinteger(L, (int)PLR_STATE_CYCLONE); lua_setglobal(L, "XTECH_STATE_CYCLONE");
    lua_pushinteger(L, (int)PLR_STATE_SHELL); lua_setglobal(L, "XTECH_STATE_SHELL");
    lua_newtable(L);
    for(int id = 1; id <= maxNPCType; ++id)
    {
        if(NPCTraits[id].IsABonus || NPCTraits[id].IsACoin || NPCTraits[id].IsAVine || NPCTraits[id].WontHurt)
        {
            lua_pushboolean(L, 1);
            lua_rawseti(L, -2, id);
        }
    }
    lua_setglobal(L, "_XTechNonHittableSet");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(BlockKills[id] || BlockKills2[id])
        {
            lua_pushboolean(L, 1);
            lua_rawseti(L, -2, id);
        }
    }
    lua_setglobal(L, "_XTechLavaSet");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(BlockSlope[id] != 0) { lua_pushinteger(L, BlockSlope[id]); lua_rawseti(L, -2, id); }
    }
    lua_pushinteger(L, -1); lua_rawseti(L, -2, 1378);
    lua_pushinteger(L,  1); lua_rawseti(L, -2, 1379);
    lua_pushinteger(L, -1); lua_rawseti(L, -2, 1382);
    lua_pushinteger(L,  1); lua_rawseti(L, -2, 1383);
    lua_setglobal(L, "_XTechFloorSlope");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(BlockSlope2[id] != 0) { lua_pushinteger(L, BlockSlope2[id]); lua_rawseti(L, -2, id); }
    }
    lua_pushinteger(L,  1); lua_rawseti(L, -2, 1380);
    lua_pushinteger(L, -1); lua_rawseti(L, -2, 1381);
    lua_pushinteger(L,  1); lua_rawseti(L, -2, 1384);
    lua_pushinteger(L, -1); lua_rawseti(L, -2, 1385);
    lua_setglobal(L, "_XTechCeilSlope");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(BlockSlope[id] != 0 || BlockSlope2[id] != 0) { lua_pushboolean(L, 1); lua_rawseti(L, -2, id); }
    }
    for(int id = 1378; id <= 1385; ++id) { lua_pushboolean(L, 1); lua_rawseti(L, -2, id); }
    lua_setglobal(L, "_XTechSlopeSet");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(BlockIsSizable[id] || BlockOnlyHitspot1[id]) { lua_pushboolean(L, 1); lua_rawseti(L, -2, id); }
    }
    lua_setglobal(L, "_XTechSemisolidSet");

    lua_newtable(L);
    for(int id = 1; id <= maxNPCType; ++id)
    {
        if(NPCTraits[id].IsABonus) { lua_pushboolean(L, 1); lua_rawseti(L, -2, id); }
    }
    lua_setglobal(L, "_XTechBonusNpcSet");

    lua_newtable(L);
    for(int id = 1; id <= maxBlockType; ++id)
    {
        if(!BlockNoClipping[id] && !BlockIsSizable[id] && !BlockOnlyHitspot1[id] && !BlockKills[id] && !BlockKills2[id])
        {
            lua_pushboolean(L, 1); lua_rawseti(L, -2, id);
        }
    }
    lua_setglobal(L, "_XTechSolidBlockSet");

    lua_newtable(L);
    for(int id = 1; id <= maxNPCType; ++id)
    {
        if(NPCTraits[id].IsABlock) { lua_pushboolean(L, 1); lua_rawseti(L, -2, id); }
    }
    lua_setglobal(L, "_XTechPlayerSolidSet");

    lua_pushcfunction(L, l_require, "require");
    lua_setglobal(L, "require");

    // SMBX2 Constants + Global Event Bus + Built-in Modules (npcManager, npcutils, customPowerups, colliders, routine)
    runLuaSnippet(L, "smbx2_constants", R"LUA(
CHARACTER_MARIO = 1
WEATHER_NONE = 0
WEATHER_RAIN = 1
WEATHER_SNOW = 2
WEATHER_FOG = 3
WEATHER_SANDSTORM = 4
WEATHER_CINDERS = 5
WEATHER_WISPS = 6
WEATHER_LEAVES = 7
WEATHER_STARFALL = 8
WEATHER_STORM = 9
WEATHER_THUNDER = 10
WEATHER_BLIZZARD = 11
CHARACTER_LUIGI = 2
CHARACTER_PEACH = 3
CHARACTER_TOAD = 4
CHARACTER_LINK = 5
CHARACTER_MEGAMAN = 6
CHARACTER_WARIO = 7
CHARACTER_BOWSER = 8
CHARACTER_KLONOA = 9
CHARACTER_NINJABOMBERMAN = 10
CHARACTER_ROSALINA = 11
CHARACTER_SNAKE = 12
CHARACTER_ZELDA = 13
CHARACTER_ULTIMATERINKA = 14
CHARACTER_UNCLEBROADSWORD = 15
CHARACTER_SAMUS = 16

PLAYER_SMALL = 1
PLAYER_BIG = 2
PLAYER_FIRE = 3
PLAYER_FIREFLOWER = 3
PLAYER_LEAF = 4
PLAYER_TANOOKI = 5
PLAYER_HAMMER = 6
PLAYER_ICE = 7

DIR_LEFT = -1
DIR_RIGHT = 1

MOUNT_NONE = 0
MOUNT_BOOT = 1
MOUNT_CLOWNCAR = 2
MOUNT_YOSHI = 3

FIELD_BYTE = 1
FIELD_WORD = 2
FIELD_DWORD = 3
FIELD_FLOAT = 4
FIELD_DFLOAT = 5
FIELD_BOOL = 6
FIELD_STRING = 7

KEYS_UP = false
KEYS_UNPRESSED = false
KEYS_PRESSED = 1
KEYS_DOWN = true
KEYS_RELEASED = false

FORCEDSTATE_PIPE = 3
FORCEDSTATE_DOOR = 7
LEVEL_WIN_TYPE_NONE = 0

SCORE_10 = 1
SCORE_100 = 2
SCORE_200 = 3
SCORE_400 = 4
SCORE_800 = 5
SCORE_1000 = 6
SCORE_2000 = 7
SCORE_4000 = 8
SCORE_8000 = 9
SCORE_1UP = 10
SCORE_2UP = 11
SCORE_3UP = 12
SCORE_5UP = 13

HARM_TYPE_JUMP = 1
HARM_TYPE_FROMBELOW = 2
HARM_TYPE_NPC = 3
HARM_TYPE_PROJECTILE_USED = 4
HARM_TYPE_HELD = 5
HARM_TYPE_LAVA = 6
HARM_TYPE_SPINJUMP = 8
HARM_TYPE_OFFSCREEN = 9
HARM_TYPE_VANISH = 9
HARM_TYPE_TAIL = 7
HARM_TYPE_SWORD = 10

function table.iclone(t)
    local out = {}
    if type(t) == "table" then
        for i, v in ipairs(t) do out[i] = v end
    end
    return out
end
function table.unmap(t)
    local out = {}
    if type(t) == "table" then
        for k, v in pairs(t) do
            if v then table.insert(out, k) end
        end
    end
    return out
end

function table.ifind(t, val)
    if type(t) ~= "table" then return nil end
    for i, v in ipairs(t) do
        if v == val then return i end
    end
    return nil
end
function Warp(idx)
    return { entranceX=0, entranceY=0, entranceWidth=32, entranceHeight=32, exitX=0, exitY=0, exitWidth=32, exitHeight=32, mem=function() return 1 end }
end
isOverworld = false

function table.map(t)
    local out = {}
    if type(t) == "table" then
        for _, v in ipairs(t) do out[v] = true end
    end
    return out
end

function math.lerp(a, b, t)
    return a + (b - a) * t
end

RNG = {
    randomInt = function(a, b)
        a = math.floor((a or 0) + 0.5)
        if not b then return math.random(math.max(1, a)) end
        b = math.floor(b + 0.5)
        if a > b then a, b = b, a end
        return math.random(a, b)
    end,
    random = function(a, b)
        if not a then return math.random() end
        if not b then return math.random() * a end
        return a + math.random() * (b - a)
    end,
    randomEntry = function(tbl)
        if type(tbl) ~= 'table' or #tbl == 0 then return nil end
        return tbl[math.random(1, #tbl)]
    end,
    irandomEntry = function(tbl)
        if type(tbl) ~= 'table' or #tbl == 0 then return nil end
        return tbl[math.random(1, #tbl)]
    end,
    randomSign = function()
        return (math.random(2) == 1) and 1 or -1
    end
}

Level = Level or {}
function Level.endState() return 0 end
Level.winState = Level.endState
if LEVEL_WIN_TYPE_NONE == nil then LEVEL_WIN_TYPE_NONE = 0 end
if DIR_LEFT == nil then DIR_LEFT = -1 end
if DIR_RIGHT == nil then DIR_RIGHT = 1 end

Cheats = {
    register = function() end,
    get = function() return { active = false } end
}

Audio = {
    playSFX = function(id) SFX.play(id) end,
    SfxPlayCh = function(_, id) SFX.play(id) end,
    SfxPlayObj = function(o) SFX.play(o) end,
    SfxOpen = function(path) return SFX.open(path) end
}
playSFX = Audio.playSFX
local _rawType = type
function type(x)
    local t = _rawType(x)
    if t == "userdata" then
        local mt = getmetatable(x)
        if mt and mt.__type then return mt.__type end
    end
    return t
end
do
    local _sfxProxyMT = {
        __index = function(tbl, k) if k == "muted" then return _XTechGetSfxMuted(tbl._id) end return nil end,
        __newindex = function(tbl, k, v) if k == "muted" then _XTechSetSfxMuted(tbl._id, v == true) end end
    }
    local _sfxCache = {}
    Audio.sounds = setmetatable({}, {
        __index = function(_, id)
            if not _sfxCache[id] then _sfxCache[id] = setmetatable({ _id = id }, _sfxProxyMT) end
            return _sfxCache[id]
        end
    })
end

local _routines = {}
Routine = {
    skip = function() coroutine.yield(1) end,
    run = function(fn)
        if type(fn) ~= "function" then return end
        local co = coroutine.create(fn)
        local ok, waitF = coroutine.resume(co)
        if ok and coroutine.status(co) ~= "dead" then
            table.insert(_routines, { co = co, frames = waitF or 1 })
        end
    end,
    waitFrames = function(n) coroutine.yield(n or 1) end,
    wait = function(sec) coroutine.yield(math.max(1, math.floor((sec or 0.1) * 65))) end
}
function _XTechTickRoutines()
    for i = #_routines, 1, -1 do
        local r = _routines[i]
        r.frames = r.frames - 1
        if r.frames <= 0 then
            local ok, nextW = coroutine.resume(r.co)
            if not ok or coroutine.status(r.co) == "dead" then
                table.remove(_routines, i)
            else
                r.frames = nextW or 1
            end
        end
    end
end

Animation = { spawn = Effect.spawn }
_XTechExplosions = {}
Explosion = {}
function Explosion.register(id, radius, effect, sfx, hurtPlayer)
    _XTechExplosions[id] = { radius = radius or 64, effect = effect or 69, sfx = (sfx ~= nil) and sfx or 22, hurtPlayer = (hurtPlayer == true) }
end
function Explosion.spawn(x, y, id)
    local cfg = _XTechExplosions[id] or { radius = 64, effect = 69, sfx = 22, hurtPlayer = false }
    if cfg.sfx and cfg.sfx ~= 0 then SFX.play(cfg.sfx) end
    if cfg.effect and cfg.effect ~= 0 then Effect.spawn(cfg.effect, x, y) end
    local r = cfg.radius or 64
    local r2 = r * r
    for _, n in ipairs(NPC.getIntersecting(x - r, y - r, x + r, y + r)) do
        if n and n.isValid and not n.isHidden and not n.friendly and not n.isGenerator and n:mem(0x12A, FIELD_WORD) > 0 and n:mem(0x138, FIELD_WORD) == 0 and n:mem(0x122, FIELD_WORD) == 0 and not NPC.POWERUP_MAP[n.id] and not NPC.config[n.id].iscoin and NPC.HITTABLE_MAP[n.id] then
            local cx, cy = n.x + n.width * 0.5, n.y + n.height * 0.5
            if ((cx - x) * (cx - x) + (cy - y) * (cy - y)) <= r2 then n:harm(HARM_TYPE_NPC) end
        end
    end
    for _, b in ipairs(Block.getIntersecting(x - r, y - r, x + r, y + r)) do
        if b and not b.isHidden then
            local cx, cy = b.x + b.width * 0.5, b.y + b.height * 0.5
            local br = r + 16
            if ((cx - x) * (cx - x) + (cy - y) * (cy - y)) <= (br * br) then
                local bcfg = Block.config[b.id]
                if bcfg and bcfg.smashable > 0 then b:remove(true)
                elseif bcfg and bcfg.bumpable then b:hit() end
            end
        end
    end
end
-- SFX.open & SFX.create bound in C++ for real OGG/WAV playback

Graphics.draw = function() end
Graphics.GL_TRIANGLE_FAN = 6
Graphics.GL_TRIANGLES = 4
Graphics.glDraw = function(t)
    if type(t) ~= "table" or not t.vertexCoords or #t.vertexCoords < 6 then return end
    local vc = t.vertexCoords
    local minX, minY, maxX, maxY = vc[1], vc[2], vc[1], vc[2]
    for i = 3, #vc, 2 do
        if vc[i] < minX then minX = vc[i] end
        if vc[i] > maxX then maxX = vc[i] end
        if vc[i+1] < minY then minY = vc[i+1] end
        if vc[i+1] > maxY then maxY = vc[i+1] end
    end
    local sx, sy, sw, sh = 0, 0, -1, -1
    if t.texture and type(t.texture) == "table" and t.textureCoords and #t.textureCoords >= 6 then
        local tc = t.textureCoords
        local u0, v0, u1, v1 = tc[1], tc[2], tc[1], tc[2]
        for i = 3, #tc, 2 do
            if tc[i] < u0 then u0 = tc[i] end
            if tc[i] > u1 then u1 = tc[i] end
            if tc[i+1] < v0 then v0 = tc[i+1] end
            if tc[i+1] > v1 then v1 = tc[i+1] end
        end
        local tw = t.texture.width or 0
        local th = t.texture.height or 0
        if tw > 0 and th > 0 then
            sx = math.floor(u0 * tw + 0.5)
            sy = math.floor(v0 * th + 0.5)
            sw = math.max(1, math.floor((u1 - u0) * tw + 0.5))
            sh = math.max(1, math.floor((v1 - v0) * th + 0.5))
        end
    end
    Graphics.drawBox{
        texture = t.texture, x = minX, y = minY,
        width = maxX - minX, height = maxY - minY,
        sourceX = sx, sourceY = sy, sourceWidth = sw, sourceHeight = sh,
        priority = t.priority or -25, sceneCoords = t.sceneCoords,
        uniforms = t.uniforms, color = t.color
    }
end
Graphics.drawScreen = function() end
local _rawLoadImg = Graphics.loadImage
function Graphics.loadImageResolved(name)
    local id = _rawLoadImg(name)
    if id == 0 then return 0 end
    local w, h = Graphics.getImageSize(id)
    return { id = id, width = w, height = h, w = w, h = h }
end
Graphics.HUD_ITEMBOX = 1
function Graphics.getHUDType(c) return 1 end
function Graphics.CaptureBuffer(w, h)
    return {
        width = w or 100,
        height = h or 100,
        _isCaptureBuffer = true,
        _draws = {},
        clear = function(self) self._draws = {} end
    }
end
local _npcSpriteCache = {}
Graphics.sprites = {
    npc = setmetatable({}, {
        __index = function(t, id)
            if not _npcSpriteCache[id] then
                local img = Graphics.loadImageResolved("npc-" .. tostring(id) .. ".png")
                if type(img) ~= "table" then
                    img = { id = 0, width = 32, height = 32, w = 32, h = 32 }
                end
                _npcSpriteCache[id] = { img = img, width = img.width or 32, height = img.height or 32 }
            end
            return _npcSpriteCache[id]
        end
    })
}
local _charNames = {"mario", "luigi", "peach", "toad", "link"}
local _charSpritesByIdx = {}
local _plrImgMT = {
    __newindex = function(t, k, v)
        rawset(t, k, v)
        if k == "img" then rawset(t, "_customAssigned", true) end
    end
}
for cid, cname in ipairs(_charNames) do
    _charSpritesByIdx[cid] = {}
    for st = 1, 7 do
        _charSpritesByIdx[cid][st] = setmetatable({ img = { id = 0, width = 1000, height = 1000, w = 1000, h = 1000 }, _customAssigned = false }, _plrImgMT)
    end
    Graphics.sprites[cname] = _charSpritesByIdx[cid]
end
_XTechCharSprites = _charSpritesByIdx

setmetatable(Graphics.sprites, {
    __index = function(t, k)
        local sub = setmetatable({}, {
            __index = function(st, sk)
                local w = (k == "block" and type(sk) == "number" and sk >= 1382 and sk <= 1385) and 64 or 32
                local entry = { img = { id = 0, width = w, height = 32, w = w, h = 32 }, width = w, height = 32 }
                rawset(st, sk, entry)
                return entry
            end
        })
        rawset(t, k, sub)
        return sub
    end
})

Misc.resolveSoundFile = function(path)
    if not path then return nil end
    for _, ext in ipairs({"", ".ogg", ".wav", ".mp3"}) do
        local n = path .. ext
        local r = Misc.resolveFile(n)
            or Misc.resolveFile("powerups/" .. n)
            or Misc.resolveFile("sound/" .. n)
            or Misc.resolveFile("sounds/" .. n)
        if r then return r end
    end
    return nil
end
Misc.cheatBuffer = function() return "" end
Misc.isPaused = function() return false end
Misc.isPausedByLua = function() return false end
Misc.listFiles = function() return {} end
Misc.listDirectories = function() return {} end

Player.count = function() return #Player.get() end
Player.getNearest = function(x, y)
    local best, bestD = Player.get(1), 1e18
    for _, p in ipairs(Player.get()) do
        local d = (p.x - x)^2 + (p.y - y)^2
        if d < bestD then bestD = d; best = p end
    end
    return best
end

Particles = {
    Emitter = function()
        local em = {}
        setmetatable(em, { __index = function() return function() return em end end })
        return em
    end
}

local _blkCfgStore = {}
Block.config = setmetatable({}, {
    __index = function(_, id)
        if not _blkCfgStore[id] then
            local smash = (id == 4 or id == 60 or id == 90 or id == 186 or id == 188 or id == 226 or id == 293 or id == 457 or id == 526 or id == 668 or id == 669 or id == 721) and 3 or 0
            local bump = (smash > 0 or id == 5 or id == 8 or id == 88 or id == 193 or id == 22 or id == 169 or id == 170 or id == 192)
            local fslope = (_XTechFloorSlope and _XTechFloorSlope[id]) or 0
            local cslope = (_XTechCeilSlope and _XTechCeilSlope[id]) or 0
            _blkCfgStore[id] = { bumpable = bump, smashable = smash, floorslope = fslope, ceilingslope = cslope, playerfilter = 0, npcfilter = 0, passthrough = false }
        end
        return _blkCfgStore[id]
    end
})
function Block.iterateIntersecting(x1, y1, x2, y2)
    local list = Block.getIntersecting(x1, y1, x2, y2)
    local i = 0
    return function()
        i = i + 1
        if i <= #list then return i, list[i] end
    end
end

local _npcCfgFn = NPC.config
local _npcCfgStore = {}
local _npcBoolKeys = {
    iscoin=true, isbonus=true, powerup=true, nofireball=true, noiceball=true,
    jumphurt=true, nohurt=true, wonthurt=true, friendly=true, isinteractable=true,
    dontmove=true, nogravity=true, noblockcollision=true, luahandlesspeed=true,
    isshell=true, staticdirection=true, cliffturn=true, nowaterphysics=true,
    noyoshi=true, notcointransformable=true, spinjumpsafe=true, harmlessgrab=true,
    harmlessthrown=true, nowalldeath=true, grabside=true, grabtop=true,
    npcblock=true, npcblocktop=true, playerblock=true, playerblocktop=true,
    ignorethrownnpcs=true, linkshieldable=true, noshieldfireeffect=true, foreground=true
}
local _vanillaCoins = {[10]=true,[33]=true,[88]=true,[103]=true,[138]=true,[152]=true,[251]=true,[252]=true,[253]=true,[258]=true,[274]=true}
local _vanillaPowerups = {[9]=true,[14]=true,[34]=true,[169]=true,[170]=true,[182]=true,[183]=true,[184]=true,[185]=true,[249]=true,[250]=true,[264]=true,[273]=true,[277]=true,[293]=true,[302]=true,[303]=true,[304]=true,[305]=true,[307]=true,[959]=true,[960]=true,[961]=true}
local function _newNpcCfg(id)
    local isChuckNpc = ((id >= 311 and id <= 335) or id == 774)
    local defSpd = (isChuckNpc or id == 846 or id == 322 or id == 323) and 1 or (id == 764 and 8 or 1)
    local defHlth = isChuckNpc and 3 or 1
    local defHurtEff = isChuckNpc and 252 or 0
    local defDeathEff = isChuckNpc and 171 or 0
    return setmetatable({width=32,height=32,gfxwidth=32,gfxheight=32,gfxoffsetx=0,gfxoffsety=0,frames=1,framespeed=8,framestyle=0,holdframes=30,score=2,weight=2,terminalvelocity=8,speed=defSpd,health=defHlth,hurteffect=defHurtEff,deatheffect=defDeathEff,noiceball=isChuckNpc,npconhit=id,iscoin=_vanillaCoins[id] or false}, {
        __index = function(t, k)
            if type(k) == "string" then
                local v = rawget(t, string.lower(k))
                if v ~= nil then return v end
                if _npcBoolKeys[string.lower(k)] then return false end
            end
            return nil
        end
    })
end
NPC.config = setmetatable({}, {
    __call = function(_, id, tbl)
        if id and type(tbl) == "table" then
            if not _npcCfgStore[id] then _npcCfgStore[id] = _newNpcCfg(id) end
            for k, v in pairs(tbl) do
                if id == 323 and type(k) == "string" and string.lower(k) == "tailid" and v == 308 then v = 322 end
                _npcCfgStore[id][k] = v
                if type(k) == "string" then _npcCfgStore[id][string.lower(k)] = v end
            end
            _npcCfgFn(id, tbl)
        end
    end,
    __index = function(_, id)
        if not _npcCfgStore[id] then _npcCfgStore[id] = _newNpcCfg(id) end
        return _npcCfgStore[id]
    end
})

function NPC.iterate(ids)
    local list = {}
    if type(ids) == "table" then
        local set = table.map(ids)
        for _, n in ipairs(NPC.get()) do
            if set[n.id] then table.insert(list, n) end
        end
    elseif type(ids) == "number" then
        list = NPC.get(ids)
    else
        list = NPC.get()
    end
    local i = 0
    return function()
        i = i + 1
        if i <= #list then return i, list[i] end
    end
end
function NPC.iterateIntersecting(x1, y1, x2, y2)
    local list = NPC.getIntersecting(x1, y1, x2, y2)
    local i = 0
    return function()
        i = i + 1
        if i <= #list then return i, list[i] end
    end
end
NPC.HITTABLE = {}
for id = 1, 1000 do
    local c = NPC.config[id]
    if not _XTechNonHittableSet[id] and not (c and (c.isbonus == true or c.powerup == true or c.iscoin == true)) then
        table.insert(NPC.HITTABLE, id)
    end
end
NPC.HITTABLE_MAP = setmetatable({}, { __index = function(_, id) return id ~= 0 and not _XTechNonHittableSet[id] and not _vanillaCoins[id] end })
NPC.POWERUP = {}
function _XTechRebuildPowerupList()
    for i = #NPC.POWERUP, 1, -1 do NPC.POWERUP[i] = nil end
    local seen = {}
    local base = {9, 14, 34, 169, 170, 264, 277, 184, 185, 90, 186, 187, 302, 303, 304, 305, 306, 307}
    for _, id in ipairs(base) do
        if not seen[id] then seen[id] = true; table.insert(NPC.POWERUP, id) end
    end
    for id = 313, 1000 do
        if id ~= 793 and id ~= 794 and not seen[id] and NPC.POWERUP_MAP[id] then
            seen[id] = true
            table.insert(NPC.POWERUP, id)
        end
    end
end
NPC.POWERUP_MAP = setmetatable({}, { __index = function(_, id)
    if _vanillaPowerups[id] or id == 293 or id == 302 or id == 303 or id == 304 or id == 305 or id == 307 then return true end
    local c = _npcCfgStore[id]
    if c and c.powerup == true then return true end
    if cp and ((cp._npcToPowerup and cp._npcToPowerup[id]) or (cp._itemToPowerup and cp._itemToPowerup[id])) then return true end
    return false
end })
NPC.SWITCH_MAP = table.map{32, 238, 451, 452, 453, 454, 606, 607}
NPC.MULTIHIT_MAP = table.map{15, 39, 86, 200, 201, 209, 256, 267, 268, 280, 281}
NPC.COLLECTIBLE_MAP = setmetatable({}, { __index = function(_, id)
    if NPC.POWERUP_MAP[id] or _vanillaCoins[id] or (_XTechBonusNpcSet and _XTechBonusNpcSet[id]) then return true end
    local c = _npcCfgStore[id]
    if c and (c.iscoin == true or c.isbonus == true or c.isinteractable == true) then return true end
    return false
end })
NPC.PLAYERSOLID_MAP = setmetatable({}, { __index = function(_, id)
    if _XTechPlayerSolidSet and _XTechPlayerSolidSet[id] then return true end
    local c = _npcCfgStore[id]
    return (c and c.playerblock == true) or false
end })

local _SpriteMT = {}
_SpriteMT.__index = function(t, k)
    if k == "transform" then
        local tr = { scale = vector.v2(1, 1) }
        rawset(t, "transform", tr)
        return tr
    end
    return _SpriteMT[k]
end
function _SpriteMT:draw(args)
    if args and args.target and args.target._isCaptureBuffer then
        table.insert(args.target._draws, {
            sprite = self,
            frame = args.frame or 1,
            color = args.color
        })
        return
    end
    if not self.texture or self.texture == 0 or (type(self.texture) == 'table' and (self.texture.id or 0) == 0) then return end
    local sc = (self.transform and self.transform.scale) or self.scale
    local sx_scale = (sc and sc.x) or 1
    local sy_scale = (sc and sc.y) or 1
    if math.abs(sx_scale) <= 0.02 or math.abs(sy_scale) <= 0.02 then return end

    local baseX = (self.position and self.position.x) or self.x or 0
    local baseY = (self.position and self.position.y) or self.y or 0
    local absW = math.abs(self.width or 0)
    local absH = math.abs(self.height or 0)
    if absW <= 0.5 or absH <= 0.5 then return end

    local pv = self.align or self.pivot
    local px = (pv and pv.x) or 0
    local py = (pv and pv.y) or 0
    local rad = math.rad(self.rotation or 0)
    local cosA, sinA = math.cos(rad), math.sin(rad)
    local ox = (0.5 - px) * absW * sx_scale
    local oy = (0.5 - py) * absH * sy_scale
    local dx = baseX + ox * cosA - oy * sinA
    local dy = baseY + ox * sinA + oy * cosA

    local texW = (type(self.texture) == 'table' and self.texture.width) or absW
    local texH = (type(self.texture) == 'table' and self.texture.height) or absH
    local frXCount, frYCount = 1, 1
    if type(self.frames) == 'table' then
        frXCount = math.max(1, math.floor(self.frames.x or self.frames[1] or 1))
        frYCount = math.max(1, math.floor(self.frames.y or self.frames[2] or 1))
    else
        frYCount = math.max(1, math.floor(self.frames or 1))
    end
    local srcW = (frXCount > 1 and texW > 0) and math.floor(texW / frXCount) or texW
    local srcH = (frYCount > 1 and texH > 0) and math.floor(texH / frYCount) or absH
    local frArg = args and args.frame or 1
    local frXIdx, frYIdx = 0, 0
    if type(frArg) == 'table' then
        frXIdx = math.max(0, math.floor(frArg.x or frArg[1] or 1) - 1)
        frYIdx = math.max(0, math.floor(frArg.y or frArg[2] or 1) - 1)
    else
        frYIdx = math.max(0, math.floor(frArg) - 1)
    end
    frXIdx = math.max(0, math.min(frXCount - 1, frXIdx))
    frYIdx = math.max(0, math.min(frYCount - 1, frYIdx))
    local srcX = frXIdx * srcW
    local srcY = frYIdx * srcH
    local drawW = (self.width < 0 and -absW or absW) * sx_scale
    local drawH = absH * sy_scale

    Graphics.drawBox{
        texture = self.texture,
        x = dx,
        y = dy,
        width = drawW,
        height = drawH,
        sourceX = srcX,
        sourceY = srcY,
        sourceWidth = srcW,
        sourceHeight = srcH,
        rotation = self.rotation or 0,
        centered = true,
        sceneCoords = (args and args.sceneCoords) or false,
        priority = (args and args.priority) or self.priority or -25,
        color = (function() local c = (args and args.color) or self.color; if self.opacity ~= nil then if c then c = c .. ((c.a or 1) * self.opacity) else c = Color.white .. self.opacity end end return c end)()
    }
end

local _rawDrawBox = Graphics.drawBox
function Graphics.drawBox(t, ...)
    if type(t) == "table" and t.texture and type(t.texture) == "table" and t.texture._isCaptureBuffer then
        local buf = t.texture
        local tw = t.width or buf.width
        local th = t.height or buf.height
        if tw <= 0 or th <= 0 then return end
        for _, d in ipairs(buf._draws) do
            if d._isPlayerRender then
                local texId, sx, sy, offX, offY, pw, ph = Graphics._getPlayerRenderInfo(d.playerIdx, d.frame, d.direction)
                if texId and texId > 0 then
                    local rx = d.x or (buf.width * 0.5 - pw * 0.5)
                    local ry = d.y or (buf.height * 0.5 - ph * 0.5)
                    local offDx = (rx + offX + 50) - buf.width * 0.5
                    local offDy = (ry + offY + 50) - buf.height * 0.5
                    local rad = math.rad(t.rotation or 0)
                    local cosA, sinA = math.cos(rad), math.sin(rad)
                    local baseCx = t.centered and (t.x or 0) or ((t.x or 0) + tw * 0.5)
                    local baseCy = t.centered and (t.y or 0) or ((t.y or 0) + th * 0.5)
                    local cx = baseCx + offDx * cosA - offDy * sinA
                    local cy = baseCy + offDx * sinA + offDy * cosA
                    _rawDrawBox{
                        texture = texId, x = cx, y = cy, width = 100, height = 100,
                        sourceX = sx, sourceY = sy, sourceWidth = 100, sourceHeight = 100,
                        rotation = t.rotation or 0, centered = true,
                        sceneCoords = t.sceneCoords, priority = t.priority or -25, color = d.color
                    }
                end
            else
                local sp = d.sprite
                local oldPos = sp.position
                local oldX, oldY = sp.x, sp.y
                local cx = (t.x or 0) + tw * 0.5
                local cy = (t.y or 0) + th * 0.5
                sp.position = { x = cx, y = cy }
                sp:draw{ frame = d.frame, color = d.color, sceneCoords = t.sceneCoords, priority = t.priority }
                sp.position = oldPos
                sp.x, sp.y = oldX, oldY
            end
        end
        return
    end
    return _rawDrawBox(t, ...)
end

Sprite = setmetatable({
    align = {
        CENTER = {x = 0.5, y = 0.5, [1] = 0.5, [2] = 0.5},
        CENTRE = {x = 0.5, y = 0.5, [1] = 0.5, [2] = 0.5},
        TOPLEFT = {x = 0, y = 0, [1] = 0, [2] = 0},
        BOTTOM = {x = 0.5, y = 1, [1] = 0.5, [2] = 1}
    },
    box = function(opts) return Sprite(opts) end
}, {
    __call = function(_, opts)
        opts = opts or {}
        local tex = opts.texture or 0
        local framesX, framesY, framesField = 1, 1, 1
        if type(opts.frames) == 'table' then
            framesX = math.max(1, math.floor(opts.frames.x or opts.frames[1] or 1))
            framesY = math.max(1, math.floor(opts.frames.y or opts.frames[2] or 1))
            framesField = { x = framesX, y = framesY }
        else
            framesY = math.max(1, math.floor(opts.frames or 1))
            framesField = framesY
        end
        local w, h = 0, 0
        if type(tex) == 'table' then w = tex.width or 0; h = tex.height or 0 elseif tex ~= 0 then w, h = Graphics.getImageSize(tex) end
        if framesX > 1 and w > 0 then w = math.floor(w / framesX) end
        if framesY > 1 and h > 0 then h = math.floor(h / framesY) end
        return setmetatable({
            texture = tex,
            frames = framesField,
            x = opts.x or 0,
            y = opts.y or 0,
            position = opts.position,
            width = opts.width or w,
            height = opts.height or h,
            pivot = opts.align or opts.pivot or {x = 0, y = 0},
            texpivot = opts.texpivot or {x = 0, y = 0},
            scale = opts.scale or {x = 1, y = 1},
            priority = opts.priority
        }, _SpriteMT)
    end
})


HARM_TYPE_EXT_HAMMER = 3
HARM_TYPE_EXT_FIRE = 3
function math.sign(x) if x > 0 then return 1 elseif x < 0 then return -1 else return 0 end end
function math.clamp(x, a, b) return math.max(a, math.min(b, x)) end

LegacyRNG = { generateNumber = function() return math.random() end }
Shader = setmetatable({ fromFile = function() return { compileFromFile = function() end } end }, { __call = function() return { compileFromFile = function() end } end })
Misc.multiResolveFile = function(...)
    for _, name in ipairs({...}) do
        local p = Misc.resolveFile(name)
        if p then return p end
    end
    return nil
end

local _ColorMT
_ColorMT = {
    __concat = function(c, alpha)
        return setmetatable({ r = c.r, g = c.g, b = c.b, a = alpha or 1 }, _ColorMT)
    end,
    __mul = function(a, b)
        if type(a) == "number" then return setmetatable({ r = b.r, g = b.g, b = b.b, a = (b.a or 1) * a }, _ColorMT)
        elseif type(b) == "number" then return setmetatable({ r = a.r, g = a.g, b = a.b, a = (a.a or 1) * b }, _ColorMT)
        else return setmetatable({ r = (a.r or 1)*(b.r or 1), g = (a.g or 1)*(b.g or 1), b = (a.b or 1)*(b.b or 1), a = (a.a or 1)*(b.a or 1) }, _ColorMT) end
    end
}
local function makeColor(r, g, b, a)
    return setmetatable({ r = r or 1, g = g or 1, b = b or 1, a = a or 1 }, _ColorMT)
end
Color = {
    white = makeColor(1, 1, 1, 1),
    black = makeColor(0, 0, 0, 1),
    red = makeColor(1, 0, 0, 1),
    blue = makeColor(0, 0, 1, 1),
    green = makeColor(0, 1, 0, 1),
    orange = makeColor(1, 0.5, 0, 1),
    yellow = makeColor(1, 1, 0, 1),
    purple = makeColor(0.5, 0, 1, 1),
    pink = makeColor(1, 0.4, 0.7, 1),
    cyan = makeColor(0, 1, 1, 1),
    fromHexRGB = function(hex)
        local r = math.floor(hex / 65536) % 256
        local g = math.floor(hex / 256) % 256
        local b = hex % 256
        return makeColor(r/255, g/255, b/255, 1)
    end
}

function table.join(...)
    local out = {}
    for i = 1, select("#", ...) do
        local t = select(i, ...)
        if type(t) == "table" then
            for k, v in pairs(t) do
                if out[k] == nil then out[k] = v end
            end
        end
    end
    return out
end
if not load then
    function load() return function() return {} end end
end
NPC_TFCAUSE_NONE, NPC_TFCAUSE_HIT, NPC_TFCAUSE_AI, NPC_TFCAUSE_SWITCH, NPC_TFCAUSE_CONTAINER, NPC_TFCAUSE_DESPAWN = 0, 1, 2, 3, 4, 5
directionOffset = directionOffset or { [-1] = 0, [0] = 0, [1] = 7 }
local _effCfgCache = {}
Effect.config = setmetatable({}, {
    __index = function(_, id)
        if not _effCfgCache[id] then _effCfgCache[id] = Effect._getConfig(id) end
        return _effCfgCache[id]
    end
})
local _listMT
_listMT = {
    __concat = function(a, b)
        local res = setmetatable({}, _listMT)
        local sets = {}
        if type(a) == "table" then
            for _, v in ipairs(a) do table.insert(res, v) end
            if a._sets then for _, mp in ipairs(a._sets) do table.insert(sets, mp) end end
        end
        if type(b) == "table" then
            for _, v in ipairs(b) do table.insert(res, v) end
            if b._sets then for _, mp in ipairs(b._sets) do table.insert(sets, mp) end end
        end
        if #sets > 0 then res._sets = sets end
        return res
    end
}

lunatime.drawtick = lunatime.tick
Block.LAVA = setmetatable({}, _listMT)
Block.LAVA_MAP = _XTechLavaSet or table.map{30, 371, 404, 405, 406, 420}
function BGO.iterateIntersecting(x1, y1, x2, y2)
    local list = BGO.getIntersecting(x1, y1, x2, y2)
    local i = 0
    return function()
        i = i + 1
        if i <= #list then return i, list[i] end
    end
end
function Misc.canCollideWith(a, b)
    if not a or not b then return false end
    if b.isHidden then return false end
    return true
end

Block.SOLID_MAP = setmetatable({}, { __index = function(_, id) if id == 0 then return false end; if _XTechSolidBlockSet and _XTechSolidBlockSet[id] then return true end; if id > 700 then local c = Block.config[id]; return not (c and c.passthrough == true) end; return false end })
Block.HURT_MAP = table.map{30, 109, 267, 268, 269, 371, 404, 405, 406, 420}
Block.SOLID = setmetatable({ _sets = { Block.SOLID_MAP } }, _listMT)
Block.PLAYER = setmetatable({ _sets = { Block.PLAYER_MAP } }, _listMT)
Block.NONSOLID = setmetatable({}, _listMT)
Block.HURT = setmetatable({ _sets = { Block.HURT_MAP } }, _listMT)
Block.MEGA_SMASH = setmetatable({4, 60, 90, 186, 188, 226, 293, 457, 526, 668, 669, 721}, _listMT)
Block.SEMISOLID = setmetatable({ _sets = { Block.SEMISOLID_MAP } }, _listMT)
Block.LAVA._sets = { Block.LAVA_MAP }
if not table.icontains then
    function table.icontains(t, v)
        if type(t) ~= "table" then return false end
        for _, x in ipairs(t) do if x == v then return true end end
        if t == Block.SOLID then return Block.SOLID_MAP[v] end
        return false
    end
end
if KEYS_UP == nil then KEYS_UP = false end
if KEYS_DOWN == nil then KEYS_DOWN = true end
if KEYS_PRESSED == nil then KEYS_PRESSED = 1 end
if KEYS_RELEASED == nil then KEYS_RELEASED = 0 end
Block.SLOPE_MAP = _XTechSlopeSet or table.map{299,300,301,302,305,306,307,308,309,310,311,312,313,314,315,316,317,318,319,321,324,325,326,327,328,329,332,333,334,335,340,341,342,343,357,358,359,360,361,362,363,364,365,366,367,368,472,474,476,479,480,482,485,486,1378,1379,1380,1381,1382,1383,1384,1385}
Block.MEGA_SMASH_MAP = table.map{4, 60, 90, 186, 188, 226, 293, 457, 526, 668, 669, 721}
Block.MEGA_STURDY_MAP = Block.MEGA_STURDY_MAP or table.map{668, 669}
Block.PLAYER_MAP = table.map{622, 623, 624, 625, 631, 639, 641, 643, 645, 647, 649, 651, 653, 655, 657, 659, 661, 663}
Block.SEMISOLID_MAP = _XTechSemisolidSet or {}
Block.MEGA_HIT_MAP = setmetatable({}, { __index = function(_, id) local c = Block.config[id]; return (c and c.bumpable == true) or false end })
Block.SLOPE_LR_FLOOR_MAP = {}
Block.SLOPE_RL_FLOOR_MAP = {}
if _XTechFloorSlope then
    for id, dir in pairs(_XTechFloorSlope) do
        if dir < 0 then Block.SLOPE_LR_FLOOR_MAP[id] = true
        elseif dir > 0 then Block.SLOPE_RL_FLOOR_MAP[id] = true end
    end
end
-- Helper to prevent destroying non-smashable solid ground
function Block.isSmashable(id)
    return Block.MEGA_SMASH_MAP[id] or (Block.config[id] and Block.config[id].smashable and Block.config[id].smashable >= 3)
end



_XTechGlobalEvents = { onStart={}, onTick={}, onTickEnd={}, onInputUpdate={}, onCameraUpdate={}, onDraw={}, onCameraDraw={}, onPlayerHurt={}, onPlayerHarm={}, onExit={}, onNPCHarm={}, onNPCKill={}, onPostNPCKill={}, onPostNPCCollect={}, onNPCCollect={}, onBlockHit={}, onNPCTransform={} }
function registerEvent(tbl, evt, fnName)
    if type(tbl) ~= "table" or not evt then return end
    local f = tbl[fnName or evt]
    if type(f) == "function" and _XTechGlobalEvents[evt] then
        table.insert(_XTechGlobalEvents[evt], f)
    end
end
function _XTechDispatchEvent(evt, ...)
    local list = _XTechGlobalEvents[evt]
    if not list then return false end
    for i = 1, #list do
        local res = list[i](...)
        if res == true then return true end
    end
    return false
end
)LUA");

    runLuaSnippet(L, "smbx2_modules", R"LUA(
vector = {}
local v_mt
local v_methods = {
    length = function(self) return math.sqrt(self.x*self.x + self.y*self.y) end,
    sqrlength = function(self) return self.x*self.x + self.y*self.y end,
    normalize = function(self)
        local l = self:length()
        if l == 0 then return vector.v2(0, 0) end
        return vector.v2(self.x / l, self.y / l)
    end,
    rotate = function(self, deg)
        local r = math.rad(deg)
        local c, s = math.cos(r), math.sin(r)
        return vector.v2(self.x*c - self.y*s, self.x*s + self.y*c)
    end,
    project = function(self, other)
        local d = other:sqrlength()
        if d == 0 then return vector.v2(0, 0) end
        local k = (self.x * other.x + self.y * other.y) / d
        return vector.v2(other.x * k, other.y * k)
    end
}
v_mt = {
    __add = function(a, b)
        if type(a) == "number" then return vector.v2(a + (b.x or 0), a + (b.y or 0)) end
        if type(b) == "number" then return vector.v2((a.x or 0) + b, (a.y or 0) + b) end
        return vector.v2((a.x or 0) + (b.x or 0), (a.y or 0) + (b.y or 0))
    end,
    __sub = function(a, b)
        if type(a) == "number" then return vector.v2(a - (b.x or 0), a - (b.y or 0)) end
        if type(b) == "number" then return vector.v2((a.x or 0) - b, (a.y or 0) - b) end
        return vector.v2((a.x or 0) - (b.x or 0), (a.y or 0) - (b.y or 0))
    end,
    __mul = function(a, b)
        if type(a) == "number" then return vector.v2(a * b.x, a * b.y) end
        if type(b) == "number" then return vector.v2(a.x * b, a.y * b) end
        return a.x * b.x + a.y * b.y
    end,
    __unm = function(a) return vector.v2(-a.x, -a.y) end,
    __div = function(a, b)
        if type(b) == "number" then return vector.v2((a.x or 0) / b, (a.y or 0) / b) end
        if type(a) == "number" then return vector.v2(a / (b.x or 1), a / (b.y or 1)) end
        return vector.v2((a.x or 0) / (b.x or 1), (a.y or 0) / (b.y or 1))
    end,
    __index = function(t, k)
        if k == 1 or k == "1" then return t.x end
        if k == 2 or k == "2" then return t.y end
        return v_methods[k]
    end
}
function vector.v2(x, y)
    return setmetatable({x = x or 0, y = y or 0}, v_mt)
end
setmetatable(vector, { __call = function(_, x, y) return vector.v2(x, y) end })
vector.zero2 = vector.v2(0, 0)
vector.up2 = vector.v2(0, -1)
vector.down2 = vector.v2(0, 1)
vector.left2 = vector.v2(-1, 0)
vector.right2 = vector.v2(1, 0)
Sprite.align = { CENTER = vector.v2(0.5, 0.5), CENTRE = vector.v2(0.5, 0.5), TOPLEFT = vector.v2(0, 0), BOTTOM = vector.v2(0.5, 1) }

easing = {
    linear = function(t, b, c, d) return c * t / d + b end,
    inQuad = function(t, b, c, d) t = t / d; return c * t * t + b end,
    outQuad = function(t, b, c, d) t = t / d; return -c * t * (t - 2) + b end,
    inOutQuad = function(t, b, c, d)
        t = t / (d / 2)
        if t < 1 then return c / 2 * t * t + b end
        t = t - 1
        return -c / 2 * (t * (t - 2) - 1) + b
    end,
    inCubic = function(t, b, c, d) t = t / d; return c * t * t * t + b end,
    outCubic = function(t, b, c, d) t = t / d - 1; return c * (t * t * t + 1) + b end,
    outSine = function(t, b, c, d) return c * math.sin(t / d * (math.pi / 2)) + b end,
    inOutSine = function(t, b, c, d) return -c / 2 * (math.cos(math.pi * t / d) - 1) + b end,
    outBack = function(t, b, c, d, s) s = s or 1.70158; t = t / d - 1; return c * (t * t * ((s + 1) * t + s) + 1) + b end
}
setmetatable(easing, { __index = function() return easing.linear end })

npcManager = {}
function npcManager.setNpcSettings(t)
    if type(t) == "table" and t.id then
        NPC.config(t.id, t)
        return NPC.config[t.id]
    end
    return t
end
local _XTechNpcDeathEffects = {}
_XTechCustomEffects = _XTechCustomEffects or {}
local _customEffImgCache = {}
function _XTechSpawnCustomEffect(id, x, y, frames, framespeed, centered, variants, variant, prio, isFireballAI, hasFrames, framestyle, centerAlign, isArcAI, xOff, yOff, lifetime, pngPath, isDropAI, effGrav, rotSpd, hasSpdY, initSpdY)
    local img = _customEffImgCache[id]
    if not img then
        img = (pngPath and Graphics.loadImageResolved(pngPath)) or Graphics.loadImageResolved("effect-" .. tostring(id) .. ".png")
        if type(img) ~= "table" or (img.id or 0) == 0 then return nil end
        _customEffImgCache[id] = img
    end
    variants = math.max(1, variants or 1)
    variant = math.max(1, math.min(variants, variant or 1))
    local fw = img.width or 32
    if isFireballAI and not hasFrames then
        frames = math.max(1, math.floor((img.height or fw) / (math.max(1, fw) * variants)))
        if frames == 1 then framespeed = 14 end
    end
    frames = math.max(1, frames or 1)
    framespeed = (framespeed ~= nil) and math.max(0, framespeed) or 4
    if framespeed == 0 and (lifetime or 0) <= 0 then framespeed = 4 end
    framestyle = (framestyle and framestyle > 0) and framestyle or 0
    local dirMult = (framestyle == 1) and 2 or 1
    local fh = math.floor((img.height or 32) / (frames * variants * dirMult))
    local eff = {
        img = img,
        x = centerAlign and x or (centered and (x - fw * 0.5) or x),
        y = centerAlign and y or (centered and (y - fh * 0.5) or y),
        centerAlign = centerAlign or false,
        framestyle = framestyle,
        direction = -1,
        width = fw,
        height = fh,
        speedX = 0,
        speedY = hasSpdY and initSpdY or (isArcAI and -5 or (isDropAI and -3.5 or 0)),
        gravity = (effGrav and effGrav >= 0) and effGrav or ((isArcAI or isDropAI) and 0.25 or 0),
        rotSpeed = rotSpd or 0,
        angle = 0,
        arcAI = isArcAI,
        dropAI = isDropAI,
        fw = fw,
        fh = fh,
        frames = frames,
        framespeed = framespeed,
        rowOffset = (variant - 1) * frames,
        frame = 0,
        timer = 0,
        priority = prio or -5,
        fireballAI = isFireballAI,
        xOff = xOff or 0,
        yOff = yOff or 0,
        lifetime = (lifetime and lifetime > 0) and lifetime or (isArcAI and 65 or 0),
        age = 0,
        isHidden = false,
        realignChildren = function() end,
        kill = function(self) self._dead = true end
    }
    eff.effects = { eff }
    table.insert(_XTechCustomEffects, eff)
    return eff
end
function _XTechTickCustomEffects()
    for i = #_XTechCustomEffects, 1, -1 do
        local e = _XTechCustomEffects[i]
        if e._dead then
            table.remove(_XTechCustomEffects, i)
        else
            if e.arcAI or e.dropAI then e.speedY = math.min(10, (e.speedY or 0) + (e.gravity or 0.25)) end
            e.x = e.x + (e.speedX or 0)
            e.y = e.y + (e.speedY or 0)
            if e.rotSpeed and e.rotSpeed ~= 0 then e.angle = (e.angle or e.rotation or 0) + e.rotSpeed end
            if e.lifetime and e.lifetime > 0 and (e.frames == 1 or e.framespeed == 0) then
                e.age = (e.age or 0) + 1
                e.timer = e.age
                if e.frames == 6 and e.framespeed == 0 then
                    if e.age <= 4 then e.frame = 0 elseif e.age <= 8 then e.frame = 1
                    elseif e.age < e.lifetime - 10 then e.frame = 2 + (math.floor(e.age / 8) % 2)
                    elseif e.age < e.lifetime - 5 then e.frame = 4 else e.frame = 5 end
                elseif e.frames > 1 and e.age % 4 == 0 then e.frame = (e.frame + 1) % e.frames end
                if e.age >= e.lifetime then table.remove(_XTechCustomEffects, i) end
            elseif e.arcAI and e.frames > 1 then
                e.age = (e.age or 0) + 1
                e.timer = e.timer + 1
                if e.timer >= e.framespeed then
                    e.timer = 0; e.frame = (e.frame + 1) % e.frames
                end
                local lt = (e.lifetime and e.lifetime > 0) and e.lifetime or 65
                if e.age >= lt then table.remove(_XTechCustomEffects, i) end
            else
                e.timer = e.timer + 1
                if e.timer >= e.framespeed then
                    e.timer = 0; e.frame = e.frame + 1
                    if e.frame >= e.frames then table.remove(_XTechCustomEffects, i) end
                end
            end
        end
    end
end
function _XTechDrawCustomEffects()
    for _, e in ipairs(_XTechCustomEffects) do
        if not e._dead and not e.isHidden then
            local col = nil
            if e.fireballAI and e.frames == 1 then
                col = Color.white .. math.max(0, 1 - (e.timer / math.max(1, e.framespeed)))
            end
            local dirOff = (e.framestyle == 1 and (e.direction or -1) > 0) and e.frames or 0
            Graphics.drawBox{ texture = e.img, x = e.x + (e.xOff or 0), y = e.y + (e.yOff or 0), sourceX = 0, sourceY = ((e.rowOffset or 0) + dirOff + e.frame) * e.fh, sourceWidth = e.fw, sourceHeight = e.fh, width = e.fw, height = e.fh, rotation = e.angle or e.rotation or 0, centered = e.centerAlign or false, sceneCoords = true, priority = e.priority or -5, color = col }
        end
    end
end
function npcManager.registerHarmTypes(id, harmTypes, effectMap)
    if id and type(harmTypes) == "table" then
        NPC.setHarmTypes(id, harmTypes)
    end
    if id and type(effectMap) == "table" then
        _XTechNpcDeathEffects[id] = effectMap
    end
end
function npcManager.registerDefines(id, defs)
    if id and type(defs) == "table" then
        for _, d in ipairs(defs) do
            if d == NPC.UNHITTABLE then
                _XTechNonHittableSet[id] = true
                if NPC.setUnhittable then NPC.setUnhittable(id) end
                for i = #NPC.HITTABLE, 1, -1 do
                    if NPC.HITTABLE[i] == id then table.remove(NPC.HITTABLE, i) end
                end
            end
        end
    end
end
local _npcRegisteredEvents = {}
function npcManager.registerEvent(id, tbl, evtName, fnName)
    if not id or type(tbl) ~= "table" then return end
    local f = tbl[fnName or evtName]
    if type(f) ~= "function" then return end
    local map = {
        onInitNPC="onInit", onInit="onInit", onStartNPC="onInit", onStart="onInit",
        onTickNPC="onTick", onTick="onTick",
        onTickEndNPC="onTickEnd", onTickEnd="onTickEnd",
        onDrawNPC="onDraw", onDraw="onDraw",
        onNPCHarm="onHarm", onHarm="onHarm",
        onNPCKill="onKill", onKill="onKill"
    }
    local k = map[evtName]
    if k then
        _npcRegisteredEvents[id] = _npcRegisteredEvents[id] or {}
        local prev = _npcRegisteredEvents[id][k]
        if prev and prev ~= f then
            local chain = function(...)
                prev(...)
                return f(...)
            end
            _npcRegisteredEvents[id][k] = chain
            local reg = {}
            reg[k] = chain
            NPC.register(id, reg, true)
        else
            _npcRegisteredEvents[id][k] = f
            local reg = {}
            reg[k] = f
            NPC.register(id, reg, true)
        end
    end
end

npcutils = {}
function npcutils.getNearestPlayer(v)
    return Player.getNearest(v.x + v.width*0.5, v.y + v.height*0.5)
end
function npcutils.faceNearestPlayer(v)
    local p = npcutils.getNearestPlayer(v)
    if p then
        v.direction = ((p.x + p.width*0.5) < (v.x + v.width*0.5)) and -1 or 1
    end
end
function npcutils.applyLayerMovement(v) end
function npcutils.drawNPC(v, args) end
function npcutils.hideLayer(name) end
function npcutils.hideNPC(v) if v then v.animationFrame = -999 end end
function npcutils.getFrameByFramestyle(v, args)
    args = args or {}
    local cfg = v and NPC.config[v.id] or {}
    local framestyle = args.framestyle or cfg.framestyle or 0
    local frames = args.frames or cfg.frames or 1
    local frame = args.frame or (v and v.animationFrame) or 0
    local dir = args.direction or (v and v.direction) or -1
    if framestyle == 1 and dir == 1 then
        frame = frame + frames
    elseif framestyle == 2 then
        if dir == 1 then frame = frame + frames end
        if v and (v.heldIndex or 0) > 0 then frame = frame + frames * 2 end
    end
    return frame
end

local colliders = {}
colliders.NPC = 1
colliders.BLOCK = 2
colliders.BLOCK_SOLID = Block.SOLID
colliders.BLOCK_SEMISOLID = Block.SEMISOLID
colliders.BLOCK_HURT = Block.HURT
colliders.BLOCK_PLAYER = Block.PLAYER
colliders.BLOCK_NONSOLID = Block.NONSOLID
colliders.BLOCK_LAVA = Block.LAVA
function colliders.bounceResponse(p, spd)
    if not p then return end
    p.speedY = -math.abs(spd or 8)
    if p.mem then p:mem(0x11C, 2, 0) end
end
function colliders.collideBlock(shape, target, filter)
    local bx, by, bw, bh
    if shape and shape.x and shape.y then
        if shape.type == "circle" then local r = shape.r or shape.radius or 0; bx, by, bw, bh = shape.x - r, shape.y - r, r*2, r*2
        elseif shape.type == "rect" then bw, bh = shape.width or 0, shape.height or 0; bx, by = shape.x - bw*0.5, shape.y - bh*0.5
        else bx, by, bw, bh = shape.x, shape.y, shape.width or 0, shape.height or 0 end
    end
    if not bx then return false, nil, {} end
    local idSet = nil
    if type(target) == "table" and not target._sets then idSet = table.map(target) end
    local out = {}
    for _, b in ipairs(Block.getIntersecting(bx, by, bx + bw, by + bh)) do
        local ok = true
        if type(target) == "table" and target._sets then
            ok = false
            for _, mp in ipairs(target._sets) do if mp[b.id] then ok = true break end end
        elseif idSet then
            ok = idSet[b.id] == true
        end
        if ok and (not filter or filter(b)) then table.insert(out, b) end
    end
    return (#out > 0), out[1], out
end
local function _segSeg(ax, ay, bx, by, cx, cy, dx, dy)
    local rX, rY, sX, sY = bx - ax, by - ay, dx - cx, dy - cy
    local denom = rX * sY - rY * sX
    if math.abs(denom) < 1e-8 then return nil end
    local u = ((cx - ax) * rY - (cy - ay) * rX) / denom
    local t = ((cx - ax) * sY - (cy - ay) * sX) / denom
    if t >= 0 and t <= 1 and u >= 0 and u <= 1 then return t, ax + t * rX, ay + t * rY end
    return nil
end
function colliders.raycast(pt, dir, targets)
    if not pt or not dir or type(targets) ~= "table" then return nil end
    local x1, y1 = pt.x, pt.y
    local x2, y2 = x1 + dir.x, y1 + dir.y
    local bestT, bestX, bestY, bestN, bestO = 2, nil, nil, nil, nil
    for _, o in ipairs(targets) do
        if o and o.x and o.y and o.width and o.height then
            local bx, by, bw, bh = o.x, o.y, o.width, o.height
            if o.id and Block.SLOPE_LR_FLOOR_MAP and Block.SLOPE_LR_FLOOR_MAP[o.id] then
                local t, hx, hy = _segSeg(x1, y1, x2, y2, bx, by + bh, bx + bw, by)
                if t and t < bestT then bestT, bestX, bestY, bestN, bestO = t, hx, hy, vector.v2(-bh, -bw):normalize(), o end
            elseif o.id and Block.SLOPE_RL_FLOOR_MAP and Block.SLOPE_RL_FLOOR_MAP[o.id] then
                local t, hx, hy = _segSeg(x1, y1, x2, y2, bx, by, bx + bw, by + bh)
                if t and t < bestT then bestT, bestX, bestY, bestN, bestO = t, hx, hy, vector.v2(bh, -bw):normalize(), o end
            else
                local edges = {
                    {bx, by, bx + bw, by, 0, -1},
                    {bx, by + bh, bx + bw, by + bh, 0, 1},
                    {bx, by, bx, by + bh, -1, 0},
                    {bx + bw, by, bx + bw, by + bh, 1, 0}
                }
                for _, e in ipairs(edges) do
                    local t, hx, hy = _segSeg(x1, y1, x2, y2, e[1], e[2], e[3], e[4])
                    if t and t < bestT then bestT, bestX, bestY, bestN, bestO = t, hx, hy, vector.v2(e[5], e[6]), o end
                end
            end
        end
    end
    if bestT <= 1 then
        local d = math.sqrt((bestX - x1)^2 + (bestY - y1)^2)
        return vector.v2(bestX, bestY), d, bestN, bestO
    end
    return nil
end
function colliders.FILTER_COL_NPC_DEF(v) return v and not v.friendly and not v.isHidden end
local function _colBounds(c)
    if not c or not c.x or not c.y then return nil end
    if c.type == "circle" then
        local rad = c.r or c.radius or 0
        return c.x - rad, c.y - rad, rad * 2, rad * 2
    end
    local w = c.width or (c.radius and c.radius * 2) or 0
    local h = c.height or (c.radius and c.radius * 2) or 0
    if c.type == "rect" then
        return c.x - w * 0.5, c.y - h * 0.5, w, h
    end
    return c.x, c.y, w, h
end
function colliders.Rect(x, y, w, h, rot)
    return {x=x, y=y, width=w, height=h, rotation=rot or 0, type="rect", collide=function(self, o) return colliders.collide(self, o) end}
end
function colliders.Box(x, y, w, h)
    return {x=x, y=y, width=w, height=h, type="box", collide=function(self, o) return colliders.collide(self, o) end}
end
function colliders.Circle(x, y, r)
    return {x=x, y=y, radius=r, r=r, type="circle", collide=function(self, o) return colliders.collide(self, o) end}
end
function colliders.getHitbox(o)
    return colliders.Box(o.x, o.y, o.width, o.height)
end
local function _satRectBox(r, bx, by, bw, bh)
    local hw, hh = (r.width or 0) * 0.5, (r.height or 0) * 0.5
    local bhw, bhh = bw * 0.5, bh * 0.5
    local dx, dy = (bx + bhw) - (r.x or 0), (by + bhh) - (r.y or 0)
    local rad = math.rad(r.rotation or 0)
    local ux, uy = math.cos(rad), math.sin(rad)
    local vx, vy = -uy, ux
    if math.abs(dx) >= bhw + math.abs(ux * hw) + math.abs(vx * hh) then return false end
    if math.abs(dy) >= bhh + math.abs(uy * hw) + math.abs(vy * hh) then return false end
    if math.abs(dx * ux + dy * uy) >= hw + math.abs(ux) * bhw + math.abs(uy) * bhh then return false end
    if math.abs(dx * vx + dy * vy) >= hh + math.abs(vx) * bhw + math.abs(vy) * bhh then return false end
    return true
end
function colliders.collide(a, b)
    if a and a.type == "rect" and ((a.rotation or 0) % 180) ~= 0 then
        local bx, by, bw, bh = _colBounds(b)
        if not bx then return false end
        return _satRectBox(a, bx, by, bw, bh)
    end
    if b and b.type == "rect" and ((b.rotation or 0) % 180) ~= 0 then
        local ax, ay, aw, ah = _colBounds(a)
        if not ax then return false end
        return _satRectBox(b, ax, ay, aw, ah)
    end
    local ax, ay, aw, ah = _colBounds(a)
    local bx, by, bw, bh = _colBounds(b)
    if not ax or not bx then return false end
    return ax < bx + bw and ax + aw > bx and ay < by + bh and ay + ah > by
end
function colliders.speedCollide(a, b)
    if not a or not b then return false end
    local ax, ay, aw, ah = _colBounds(a)
    local bx, by, bw, bh = _colBounds(b)
    if not ax or not bx then return false end
    ax = ax + (a.speedX or 0); ay = ay + (a.speedY or 0)
    bx = bx + (b.speedX or 0); by = by + (b.speedY or 0)
    return ax < bx + bw and ax + aw > bx and ay < by + bh and ay + ah > by
end
function colliders.bounce(a, b)
    if not a or not b then return false, false end
    local ax, ay, aw, ah = _colBounds(a)
    local bx, by, bw, bh = _colBounds(b)
    if not ax or not bx then return false, false end
    local col = ax < bx + bw and ax + aw > bx and ay < by + bh and ay + ah > by
    local fromAbove = col and ((a.speedY or 0) >= 0 or (ay + ah) <= (by + bh * 0.65))
    local isSpin = false
    if a.mem then isSpin = (a:mem(0x50, 6) == true) end
    return (col and fromAbove), isSpin
end
function colliders.slash(p, o)
    if not p or not o or p.character ~= 5 then return false end
    local sp = p:mem(0x14, 2) or 0
    if sp <= 0 then return false end
    local sx = (p.direction == 1) and (p.x + p.width) or (p.x - 32)
    return colliders.collide(colliders.Box(sx, p.y, 32, p.height), o)
end
function colliders.downSlash(p, o)
    if not p or not o or p.character ~= 5 then return false end
    if p:mem(0x14, 2) == 0 and not p.isOnGround() and p.keys.down then
        return colliders.collide(colliders.Box(p.x, p.y + p.height, p.width, 20), o)
    end
    return false
end
function colliders.getColliding(args)
    local out = {}
    if not args then return out end
    local shape = args.a or ((args.b and type(args.b) ~= "number" and args.b.x) and args.b or nil)
    if not shape then return out end
    local bx, by, bw, bh = _colBounds(shape)
    if not bx then return out end
    local x1, y1, x2, y2 = bx, by, bx + bw, by + bh
    local list
    local btype = args.btype or (not args.a and args.atype) or nil
    local isLavaFilter = (args.b == Block.LAVA or args.a == Block.LAVA)
    local isSolidFilter = (btype == colliders.BLOCK and (args.b == Block.SOLID or args.a == Block.SOLID) and not args.filter)
    local other = (args.a and args.b) or args.a
    local isBlockIdList = (btype == colliders.BLOCK and type(other) == "table" and not other.x and other ~= Block.SOLID and other ~= Block.LAVA and other ~= Block.MEGA_SMASH and other ~= Block.PLAYER and other ~= Block.SEMISOLID and other ~= Block.NONSOLID and other ~= Block.HURT)
    local blockIdSet = nil
    if isBlockIdList then
        blockIdSet = {}
        for k, bid in pairs(other) do
            if type(k) == "number" and type(bid) == "number" then blockIdSet[bid] = true
            elseif type(k) == "number" and type(bid) == "boolean" and bid then blockIdSet[k] = true
            end
        end
    end
    local nearSlopes = nil
    if btype == colliders.BLOCK or isLavaFilter then
        list = Block.getIntersecting(x1, y1, x2, y2)
        if isSolidFilter then
            nearSlopes = {}
            for _, b in ipairs(list) do
                if Block.SLOPE_MAP[b.id] then table.insert(nearSlopes, b) end
            end
            if player then
                local slIdx = player:mem(0x48, FIELD_WORD)
                if slIdx and slIdx > 0 then
                    local sb = Block(slIdx)
                    if sb and sb.isValid and Block.SLOPE_MAP[sb.id] then table.insert(nearSlopes, sb) end
                end
            end
        end
    else
        list = NPC.getIntersecting(x1, y1, x2, y2)
    end
    local isNpcIdList = (btype ~= colliders.BLOCK and args.a ~= nil and type(args.b) == "table" and not args.b.x)
    for _, obj in ipairs(list) do
        local ok = (obj ~= shape)
        if ok and isLavaFilter and not Block.LAVA_MAP[obj.id] then ok = false end
        if ok and blockIdSet and not blockIdSet[obj.id] then ok = false end
        if ok and isSolidFilter then
            if Block.SLOPE_MAP[obj.id] then
                ok = false
            elseif nearSlopes and #nearSlopes > 0 and not Block.MEGA_SMASH_MAP[obj.id] and obj.contentID == 0 then
                for _, sb in ipairs(nearSlopes) do
                    if sb.x < obj.x + obj.width and sb.x + sb.width > obj.x and math.abs((sb.y + sb.height) - obj.y) <= 2.5 then
                        ok = false; break
                    end
                    if Block.SLOPE_LR_FLOOR_MAP[sb.id] and math.abs((sb.x + sb.width) - obj.x) <= 2.5 and obj.y >= sb.y - 2 and obj.y < sb.y + sb.height then
                        ok = false; break
                    end
                    if Block.SLOPE_RL_FLOOR_MAP[sb.id] and math.abs(sb.x - (obj.x + obj.width)) <= 2.5 and obj.y >= sb.y - 2 and obj.y < sb.y + sb.height then
                        ok = false; break
                    end
                end
            end
        end
        if ok and isNpcIdList and not args.filter then
            local cfg = NPC.config[obj.id]
            if obj.friendly or obj.isHidden or _XTechNonHittableSet[obj.id]
               or (cfg and (cfg.isbonus == true or cfg.powerup == true or cfg.iscoin == true)) then
                ok = false
            end
        end
        if ok and args.a.type == "circle" then
            local cx = bx + bw * 0.5
            local cy = by + bh * 0.5
            local rad = args.a.r or args.a.radius or (bw * 0.5)
            local nx = math.max(obj.x, math.min(cx, obj.x + obj.width))
            local ny = math.max(obj.y, math.min(cy, obj.y + obj.height))
            if ((cx - nx)^2 + (cy - ny)^2) > (rad * rad) then ok = false end
        end
        if ok and (not args.filter or args.filter(obj)) then
            table.insert(out, obj)
        end
    end
    return out
end

local cp = {
    _powerups = {},
    _itemToPowerup = {},
    _smallTransform = {}
}

local VANILLA_ITEM_BY_STATE = {
    [2] = 9, [3] = 14, [4] = 34, [5] = 169, [6] = 170, [7] = 264,
    [XTECH_STATE_TINY] = 307, [XTECH_STATE_AQUATIC] = 302, [XTECH_STATE_POLAR] = 303, [XTECH_STATE_CYCLONE] = 304, [XTECH_STATE_SHELL] = 305
}

function cp.getCurrentName(p)
    p = p or player
    if not p then return nil end
    local n = p.customPowerup
    return (n ~= "" and n) or nil
end

function cp.getCurrentPowerup(p)
    local n = cp.getCurrentName(p)
    return n and cp._powerups[n] or nil
end
function cp.getCurrentID(p)
    p = p or player
    if not p then return nil end
    local lib = cp.getCurrentPowerup(p)
    if lib then return lib.id or (p.customPowerupItem > 0 and p.customPowerupItem) or lib.name end
    return nil
end
function cp.canDrawStuff(p)
    p = p or player
    return p and p.forcedState == 0 and p.deathTimer == 0
end
function cp.getPowerupByName(name)
    return cp._powerups[name]
end

local _cpEnabledFor = {}
cp._blacklist = cp._blacklist or {}
function cp.blacklistCharacter(charId, name)
    if charId and name then
        cp._blacklist[charId] = cp._blacklist[charId] or {}
        cp._blacklist[charId][name] = true
    end
end
function cp.unblacklistCharacter(charId, name)
    if charId and name and cp._blacklist[charId] then
        cp._blacklist[charId][name] = nil
    end
end

function cp.setPowerup(name, p, silent)
    p = p or player
    if not p then return end
    local oldName = cp.getCurrentName(p)
    local wasEnabled = (oldName ~= nil and _cpEnabledFor[p.idx] == oldName)
    _cpEnabledFor[p.idx] = nil
    if _XTechCharSprites and _XTechCharSprites[p.character] then
        for _, entry in pairs(_XTechCharSprites[p.character]) do rawset(entry, "_customAssigned", false) end
    end
    if wasEnabled and cp._powerups[oldName] and type(cp._powerups[oldName].onDisable) == "function" then
        pcall(cp._powerups[oldName].onDisable, p)
    end
    if not name or name == "" then
        p.customPowerup = ""
        p.customPowerupTex = 0
        p.customPowerupIni = 0
        p.customPowerupItem = 0
        p.hideSprite = false
        return
    end
    if type(name) == "number" then
        cp.setPowerup("", p, true)
        p.powerup = name
        return
    end
    local lib = cp._powerups[name]
    if not lib then return end

    if not silent then
        local oldIt = (oldName and cp._powerups[oldName] and cp._powerups[oldName].items and cp._powerups[oldName].items[1]) or (oldName and p.customPowerupItem)
        if oldIt and oldIt > 0 then
            p.reservePowerup = oldIt
        elseif p.powerup >= 2 and VANILLA_ITEM_BY_STATE[p.powerup] then
            p.reservePowerup = VANILLA_ITEM_BY_STATE[p.powerup]
        end
    end

    p.customPowerup = name
    p.customPowerupItem = (lib.items and lib.items[1]) or 0
    if lib.basePowerup then
        p.powerup = lib.basePowerup
    elseif p.powerup < 2 then
        p.powerup = 2
    end

    local tex = 0
    if type(lib.spritesheets) == "table" then
        tex = lib.spritesheets[p.character] or lib.spritesheets[1] or 0
    end
    p.customPowerupTex = tex

    p.customPowerupIni = cp._resolveIni(lib, p.character)

    _cpEnabledFor[p.idx] = name
    if type(lib.onEnable) == "function" then
        local beforeBot = p.y + p.height
        if not isOverworld then pcall(lib.onEnable, p, silent) end
        if (lib.basePowerup or 2) == 1 and (p.y + p.height) > (beforeBot + 1) then
            p.y = beforeBot - p.height
        end
    end
end

function cp._resolveIni(lib, charId)
    if type(lib.iniFiles) ~= "table" then return 0 end
    local idx = (lib.iniFiles[charId] ~= nil) and charId or 1
    local v = lib.iniFiles[idx]
    if type(v) == "string" then
        v = (v ~= "") and Graphics.loadPlayerIni(v) or 0
        lib.iniFiles[idx] = v
    end
    return (type(v) == "number") and v or 0
end

function cp.transformWhenSmall(itemID, smallID)
    cp._smallTransform[itemID] = smallID
end

function cp.addPowerup(name, libPath, items)
    local _prevSkip = _XTechSkipInitAPI
    _XTechSkipInitAPI = true
    local lib = require(libPath)
    _XTechSkipInitAPI = _prevSkip
    if type(lib) ~= "table" then lib = {} end
    lib.name = name
    if type(items) == "table" then lib.items = items
    elseif items then lib.items = { items }
    else lib.items = lib.items or {} end

    function lib:getAsset(charId, asset)
        if type(asset) == "table" and asset.id then return asset end
        return { id = 0, width = 32, height = 32, w = 32, h = 32 }
    end
    function lib:registerAsset(charId, filename)
        if not filename then return 0 end
        local lower = string.lower(filename)
        if string.sub(lower, -4) == ".ini" then
            return Graphics.loadPlayerIni(filename)
        end
        local id = Graphics.loadImageResolved(filename)
        if id == 0 then id = Graphics.loadImageResolved("powerups/" .. filename) end
        return id
    end

    if type(lib.onInitPowerupLib) == "function" then
        lib.onInitPowerupLib()
    end
    if type(lib.onInitAPI) == "function" then
        lib.onInitAPI()
    end

    lib.id = (lib.items and lib.items[1]) or name
    cp._powerups[name] = lib

    for _, itemID in ipairs(lib.items) do
        cp._itemToPowerup[itemID] = name
        NPC.config(itemID, { powerup = true, isbonus = true, nohurt = true })
        NPC.register(itemID, {
            onTouch = function(v, p)
                if p.forcedState ~= 0 or p.deathTimer > 0 then return true end
                if cp.getCurrentName(p) == name then
                    local snd = (type(lib.collectSounds) == "table" and lib.collectSounds.reserve) or (type(lib.apSounds) == "table" and lib.apSounds.reserve) or 12
                    SFX.play(snd)
                    Player.playTransform(p.idx, lib.basePowerup or 2, v.id, false, true)
                    _XTechDispatchEvent("onPostNPCCollect", v, p)
                    v:kill(9)
                    return true
                end
                cp.setPowerup(name, p, false)
                p.customPowerupItem = v.id
                local savedReserve = p.reservePowerup
                _XTechDispatchEvent("onPostNPCCollect", v, p)
                if v.forcedState == 2 and savedReserve > 0 and savedReserve ~= v.id and p.reservePowerup == 0 then
                    p.reservePowerup = savedReserve
                end
                local isSmoke = (lib.forcedStateType == 2)
                local snd = (type(lib.collectSounds) == "table" and lib.collectSounds.upgrade) or (type(lib.apSounds) == "table" and lib.apSounds.upgrade)
                if not snd and name == "Mini-Mushroom" then
                    snd = Misc.resolveFile("powerups/mini-mushroom-grow.ogg") or Misc.resolveFile("mini-mushroom-grow.ogg")
                end
                if not snd then snd = isSmoke and 34 or 6 end
                if type(snd) == "table" and (snd._customSfxId or 0) == 0 and (snd.id or 0) <= 0 then
                    snd = isSmoke and 34 or 6
                end
                SFX.play(snd)
                Player.playTransform(p.idx, lib.basePowerup or 2, v.id, isSmoke, false)
                v:kill(9)
                return true
            end
        }, true)
    end

    return lib
end

function cp.addWithLibrary(libPath, items)
    return cp.addPowerup(libPath, libPath, items)
end
-- Auto-register Propeller if items were empty in the script
if cp._powerups["Propeller"] and (#cp._powerups["Propeller"].items == 0) then
    -- If there is a designated NPC ID, it can be passed or bound
end

function _XTechPowerupsTick()
    if _XTechTickRoutines then _XTechTickRoutines() end
    if _XTechTickCustomEffects then _XTechTickCustomEffects() end
    for _, p in ipairs(Player.get()) do
        -- Auto-replenish Cloud Flower clouds when landing on ground!
        if p.data and p.data.cloudFlower and type(p.data.cloudFlower.clouds) == "table" then
            local clds = p.data.cloudFlower.clouds
            local onG = p:isOnGround() and (not p.standingNPC or p.standingNPC.id ~= 852)
            for i = #clds, 1, -1 do
                local cn = clds[i]
                if not cn or not cn.isValid or cn.killed ~= 0 or cn.despawnTimer <= 0 or cn.canBeRemoved then
                    cn.canBeRemoved = true
                    if onG then
                        table.remove(clds, i)
                    end
                end
            end
            if onG and #clds == 0 then
                p.data.cloudFlower.canSummon = true
            end
        end
        local name = cp.getCurrentName(p)
        if name and cp._powerups[name] then
            local lib = cp._powerups[name]
            if _cpEnabledFor[p.idx] ~= name then
                _cpEnabledFor[p.idx] = name
                if type(lib.onEnable) == "function" then
                    lib.onEnable(p, true)
                end
            end
            local dynEntry = _XTechCharSprites and _XTechCharSprites[p.character] and _XTechCharSprites[p.character][lib.basePowerup or 3]
            if dynEntry and rawget(dynEntry, "_customAssigned") and type(dynEntry.img) == "table" and (dynEntry.img.id or 0) > 0 then
                p.customPowerupTex = dynEntry.img
            elseif type(lib.spritesheets) == "table" then
                p.customPowerupTex = lib.spritesheets[p.character] or lib.spritesheets[1] or 0
            end
            if type(lib.iniFiles) == "table" then
                p.customPowerupIni = cp._resolveIni(lib, p.character)
            else
                p.customPowerupIni = 0
            end
            -- Auto-clean dead/despawned projectiles so throwing NEVER gets stuck!
            if p.data and p.data.boomerangFlower and type(p.data.boomerangFlower.thrownBoomerangs) == "table" then
                local tb = p.data.boomerangFlower.thrownBoomerangs
                for i = #tb, 1, -1 do
                    local bnpc = tb[i]
                    if not bnpc or not bnpc.isValid or bnpc.killed ~= 0 or bnpc.despawnTimer <= 0 then
                        table.remove(tb, i)
                    end
                end
            end
            if type(lib.onTickPowerup) == "function" then
                lib.onTickPowerup(p)
            end
        end
    end
end

function _XTechPowerupsTickEnd()
    for _, p in ipairs(Player.get()) do
        local name = cp.getCurrentName(p)
        if name and cp._powerups[name] then
            local lib = cp._powerups[name]
            if type(lib.onTickEndPowerup) == "function" then
                lib.onTickEndPowerup(p)
            end
        end
    end
end

function _XTechPowerupsDrawForPlayer(idx)
    local p = Player.get(idx)
    if not p then return end
    local name = cp.getCurrentName(p)
    if name and cp._powerups[name] and _cpEnabledFor[p.idx] == name then
        local lib = cp._powerups[name]
        if type(lib.onDrawPowerup) == "function" then lib.onDrawPowerup(p) end
    end
end

function _XTechPowerupsDraw()
    for _, p in ipairs(Player.get()) do
        if not _XTechSkipDrawPlr or not _XTechSkipDrawPlr[p.idx] then
            local name = cp.getCurrentName(p)
            if name and cp._powerups[name] then
                local lib = cp._powerups[name]
                if type(lib.onDrawPowerup) == "function" then
                    lib.onDrawPowerup(p)
                end
            end
        end
    end
end

function _XTechPowerupsHurt(p)
    local name = cp.getCurrentName(p)
    if name and cp._powerups[name] then
        if (cp._powerups[name].basePowerup or 2) == 1 then
            cp.setPowerup("", p, true)
            return false
        end
        cp.setPowerup("", p, true)
        p.powerup = 2
        p.immune = 150
        SFX.play(5)
        Effect.spawn(10, p.x + p.width*0.5, p.y + p.height*0.5)
        return true
    end
    return false
end

function _XTechRestorePowerup(name, plrIdx, itemId)
    local p = Player.get(plrIdx)
    if not p then return end
    local lib = cp._powerups[name]
    if lib then
        if p.powerup <= 1 and (lib.basePowerup or 2) ~= 1 then return end
        local savedInv = p.reservePowerup
        cp.setPowerup(name, p, true)
        p.reservePowerup = savedInv
        if itemId and itemId > 0 then p.customPowerupItem = itemId end
    end
end

function _XTechClearPowerupToInventory(p)
    local name = cp.getCurrentName(p)
    if name and cp._powerups[name] then
        local oldItem = p.customPowerupItem
        cp.setPowerup("", p, true)
        if oldItem and oldItem > 0 then
            p.reservePowerup = oldItem
        end
    end
end

function _XTechPowerupsStart()
    for _, p in ipairs(Player.get()) do
        local name = cp.getCurrentName(p)
        if name and cp._powerups[name] and _cpEnabledFor[p.idx] ~= name then
            _cpEnabledFor[p.idx] = name
            if type(cp._powerups[name].onEnable) == "function" then
                cp._powerups[name].onEnable(p)
            end
        end
    end
end
registerEvent({ fn = _XTechPowerupsStart }, "onStart", "fn")
registerEvent({ fn = _XTechPowerupsTick }, "onTick", "fn")
registerEvent({ fn = _XTechPowerupsTickEnd }, "onTickEnd", "fn")
registerEvent({ fn = _XTechPowerupsDraw }, "onDraw", "fn")
registerEvent({ fn = _XTechDrawCustomEffects }, "onDraw", "fn")
registerEvent({ fn = function(v, r)
    local m = v and v.id > 300 and _XTechNpcDeathEffects[v.id]
    local entry = m and (m[r] or (r ~= 1 and r ~= 6 and r ~= 8 and r ~= 9 and r ~= 10 and (m[3] or m[4] or m[5] or m[2] or m[7])))
    if entry then
        local eid = (type(entry) == "table") and entry.id or entry
        if eid and eid > 0 then
            local e = Effect.spawn(eid, v.x + v.width * 0.5, v.y + v.height * 0.5, true)
            if not e and eid == 172 then e = Effect.spawn(171, v.x + v.width * 0.5, v.y + v.height * 0.5, true) end
            if e then
                if e.arcAI and e.speedX == 0 then e.speedX = -(v.direction or 1) * 1.5 end
                if v.direction then e.direction = v.direction end
                if type(entry) == "table" then
                    if entry.speedX ~= nil then e.speedX = entry.speedX end
                    if entry.speedY ~= nil then e.speedY = entry.speedY end
                end
            end
        end
    end
end }, "onPostNPCKill", "fn")
registerEvent({ fn = _XTechPowerupsHurt }, "onPlayerHurt", "fn")

SaveData = SaveData or { _basegame = { starcoinCounter = 0 } }
package = package or { loaded = {} }
package.loaded = package.loaded or {}
Colliders = colliders
Player.getCostume = function() return nil end
NPC.UNHITTABLE = "UNHITTABLE"
for i = 1, 1000 do NPC.HITTABLE[i] = i end
camera = Camera.get()[1]

local mods = {
    ["npcManager"] = npcManager,
    ["npcs/npcutils"] = npcutils,
    ["npcutils"] = npcutils,
    ["colliders"] = colliders,
    ["customPowerups"] = cp,
    ["customPowerup"] = cp,
    ["routine"] = Routine,
    ["rng"] = RNG,
    ["vector"] = vector,
    ["vectr"] = vector,
    ["npcs/ai/smallswitch"] = { press = function(v) if v and v.isValid then v:harm(1) end end, pressSwitch = function(v) if v and v.isValid then v:harm(1) end end },
    ["npcs/AI/smallswitch"] = { press = function(v) if v and v.isValid then v:harm(1) end end, pressSwitch = function(v) if v and v.isValid then v:harm(1) end end },
    ["playerstun"] = { stunPlayer = function() end, isStunned = function() return false end },
    ["ext/easing"] = easing,
    ["easing"] = easing,
    ["playerManager"] = {
        getCostume = function() return nil end,
        getName = function(c) return ({"mario", "luigi", "peach", "toad", "link"})[c] or "mario" end,
        getBaseID = function(c) return c or 1 end
    },
    ["npcs/AI/goalTape"] = { playerInfo = {} },
    ["blocks/ai/clearpipe"] = { registerNPC = function(id) if NPC.config[id] then NPC.config[id].useclearpipe = true end end, unregisterNPC = function(id) if NPC.config[id] then NPC.config[id].useclearpipe = false end end, registerPipe = function() end },
    ["blocks/AI/clearpipe"] = { registerNPC = function(id) if NPC.config[id] then NPC.config[id].useclearpipe = true end end, unregisterNPC = function(id) if NPC.config[id] then NPC.config[id].useclearpipe = false end end, registerPipe = function() end },
    ["npcs/AI/clearpipeNPC"] = { onTickFunctions = {}, onDrawFunctions = {} },
    ["characters/klonoa"] = { UngrabableNPCs = {} },
    ["smb3map"] = { anchorActivate = function() end, players = {}, direction = {UP=1,DOWN=2,LEFT=3,RIGHT=4}, levelFilename = "", playerspace = 4 },
    ["AI/mapitem"] = { register = function() end },
    ["npcs/ai/clearpipeNPC"] = { onTickFunctions = {}, onDrawFunctions = {} },
    ["npcs/AI/starman"] = { ignore = {} },
    ["npcs/ai/starcoin"] = { collect = function() end },
    ["npcs/AI/starcoin"] = { collect = function() end },
    ["imagic"] = {
        TYPE_BOX = 1, TYPE_CIRCLE = 2, TYPE_TRI = 3, TYPE_POLY = 4, TYPE_BOXBORDER = 5, TYPE_CIRCLEBORDER = 6,
        TEX_FILL = 1, TEX_PLACE = 2,
        ALIGN_LEFT = 1, ALIGN_CENTRE = 2, ALIGN_CENTER = 2, ALIGN_RIGHT = 3, ALIGN_TOP = 4, ALIGN_BOTTOM = 5, ALIGN_TOPLEFT = 6,
        Poly = function(args)
            args = args or {}
            local verts = args.verts or args[1] or {}
            local minX, maxX, minY, maxY = 0, 0, 0, 0
            if #verts > 0 then
                minX, maxX = verts[1].x or 0, verts[1].x or 0
                minY, maxY = verts[1].y or 0, verts[1].y or 0
                for _, pt in ipairs(verts) do
                    if (pt.x or 0) < minX then minX = pt.x end
                    if (pt.x or 0) > maxX then maxX = pt.x end
                    if (pt.y or 0) < minY then minY = pt.y end
                    if (pt.y or 0) > maxY then maxY = pt.y end
                end
            end
            local obj = {
                x = args.x or 0, y = args.y or 0,
                cx = (minX + maxX) * 0.5, cy = (minY + maxY) * 0.5,
                width = math.max(1, maxX - minX), height = math.max(1, maxY - minY),
                rotation = args.rotation or 0,
                texture = args.texture,
                scene = (args.sceneCoords ~= false),
                color = args.color,
                draw = function(self, dargs)
                    dargs = dargs or {}
                    local sc = (dargs.sceneCoords ~= nil) and dargs.sceneCoords or self.scene
                    local rad = math.rad(self.rotation or 0)
                    local cosA, sinA = math.cos(rad), math.sin(rad)
                    local rx = (self.x or 0) + self.cx * cosA - self.cy * sinA
                    local ry = (self.y or 0) + self.cx * sinA + self.cy * cosA
                    Graphics.drawBox{
                        texture = self.texture,
                        x = rx, y = ry,
                        width = self.width, height = self.height,
                        rotation = self.rotation or 0,
                        centered = true,
                        sceneCoords = sc,
                        priority = dargs.priority or -25,
                        color = dargs.color or self.color
                    }
                end
            }
            obj.Draw = obj.draw
            return obj
        end
    },
    ["blocks/blockutils"] = {
        visible = function(cam, x, y, w, h)
            if not cam then return true end
            return (x + w > cam.x and x < cam.x + cam.width and y + h > cam.y and y < cam.y + cam.height)
        end
    }
}
_XTechBuiltinMods = mods
)LUA");

    // Register _XTechBuiltinMods into _XTechLoaded registry cache so require() finds them!
    lua_getfield(L, LUA_REGISTRYINDEX, "_XTechLoaded");
    if(lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "_XTechLoaded");
    }
    lua_getglobal(L, "_XTechBuiltinMods");
    if(lua_istable(L, -1))
    {
        lua_pushnil(L);
        while(lua_next(L, -2) != 0)
        {
            lua_pushvalue(L, -2); // key
            lua_pushvalue(L, -2); // val
            lua_settable(L, -6);  // _XTechLoaded[key] = val
            lua_pop(L, 1);        // pop val
        }
    }
    lua_pop(L, 2); // _XTechBuiltinMods, _XTechLoaded
}

static bool s_globalNpcScanned = false;
static std::string s_globalNpcAppPath;
static std::unordered_map<int, std::string> s_globalNpcIni, s_globalNpcScript;
static void ensureGlobalNpcCache()
{
    if(s_globalNpcScanned && s_globalNpcAppPath == AppPath) return;
    s_globalNpcScanned = true;
    s_globalNpcAppPath = AppPath;
    s_globalNpcIni.clear(); s_globalNpcScript.clear();
    ensureGlobalDirsCached();
    for(int id = std::min(firstCustomNPCType, 311); id <= maxNPCType; ++id)
    {
        if(id < firstCustomNPCType && id != 311 && id != 312) continue;
        std::string iniN = fmt::sprintf_ne("npc-%d.ini", id);
        std::string luauN = fmt::sprintf_ne("npc-%d.luau", id);
        std::string luaN = fmt::sprintf_ne("npc-%d.lua", id);
        for(const auto& d : s_globalDirs)
        {
            if(s_globalNpcIni.find(id) == s_globalNpcIni.end())
            {
                std::string fp = d->resolveFileCaseExistsAbs(iniN);
                if(!fp.empty()) s_globalNpcIni[id] = fp;
            }
            if(s_globalNpcScript.find(id) == s_globalNpcScript.end())
            {
                std::string fp = d->resolveFileCaseExistsAbs(luauN);
                if(fp.empty()) fp = d->resolveFileCaseExistsAbs(luaN);
                if(!fp.empty()) s_globalNpcScript[id] = fp;
            }
        }
    }
}

static std::string s_localNpcScanKey;
static std::unordered_map<int, std::string> s_localNpcIni;
static std::unordered_map<int, std::string> s_localNpcScript;

static void ensureLocalNpcCache()
{
    std::string key = g_dirCustom.getCurDir() + "|" + g_dirEpisode.getCurDir();
    if(key == s_localNpcScanKey) return;
    s_localNpcScanKey = key;
    s_localNpcIni.clear();
    s_localNpcScript.clear();
    for(int id = std::min(firstCustomNPCType, 311); id <= maxNPCType; ++id)
    {
        if(id < firstCustomNPCType && id != 311 && id != 312) continue;
        std::string iniP = resolveFileAny(fmt::sprintf_ne("npc-%d.ini", id), false);
        if(!iniP.empty()) s_localNpcIni[id] = iniP;
        std::string scP = resolveFileAny(fmt::sprintf_ne("npc-%d.luau", id), false);
        if(scP.empty()) scP = resolveFileAny(fmt::sprintf_ne("npc-%d.lua", id), false);
        if(!scP.empty()) s_localNpcScript[id] = scP;
    }
}

static bool s_inWorldLoad = false;
static std::unordered_map<std::string, bool> s_scriptIsEnemyOnly;
static bool loadNpcScript(lua_State* L, int id)
{
    ensureGlobalNpcCache();
    ensureLocalNpcCache();
    std::string iniP;
    { auto it = s_localNpcIni.find(id); if(it != s_localNpcIni.end()) iniP = it->second; }
    if(iniP.empty()) { auto it = s_globalNpcIni.find(id); if(it != s_globalNpcIni.end()) iniP = it->second; }
    if(!iniP.empty())
        parseNpcIniFile(id, iniP);

    std::string p;
    { auto it = s_localNpcScript.find(id); if(it != s_localNpcScript.end()) p = it->second; }
    if(p.empty()) { auto it = s_globalNpcScript.find(id); if(it != s_globalNpcScript.end()) p = it->second; }
    if(p.empty())
        return false;
    if(s_inWorldLoad) { auto wit = s_scriptIsEnemyOnly.find(p); if(wit != s_scriptIsEnemyOnly.end() && wit->second) return false; }

    std::string cname = fmt::sprintf_ne("npc-%d", id);
    if(!compileAndPushChunk(L, p, cname.c_str()))
        return false;

    // Isolated environment with __index = _G and NPC_ID = id
    lua_newtable(L);
    lua_pushinteger(L, id);
    lua_setfield(L, -2, "NPC_ID");
    lua_newtable(L);
    lua_pushvalue(L, LUA_GLOBALSINDEX);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    lua_setfenv(L, -3);

    lua_pushvalue(L, -2); // chunk above env
    if(lua_pcall(L, 0, 1, 0) != 0)
    {
        reportError(L, cname.c_str());
        lua_pop(L, 2);
        return false;
    }

    int tblIdx = lua_istable(L, -1) ? -1 : -2;
    registerNpcTable(L, id, tblIdx, true);

    // Call onInitAPI() if present
    lua_getfield(L, tblIdx, "onInitAPI");
    if(lua_isfunction(L, -1))
    {
        if(lua_pcall(L, 0, 0, 0) != 0)
            reportError(L, cname.c_str());
    }
    else
        lua_pop(L, 1);

    lua_pop(L, 3);
    s_scriptIsEnemyOnly[p] = (!NPCTraits[id].IsABonus && !s_npcCallbacks[id].powerup);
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

static bool dispatchGlobalEvent(const char* evt)
{
    if(!s_L) return false;
    lua_getglobal(s_L, "_XTechDispatchEvent");
    if(!lua_isfunction(s_L, -1)) { lua_pop(s_L, 1); return false; }
    lua_pushstring(s_L, evt);
    if(lua_pcall(s_L, 1, 1, 0) != 0)
    {
        reportError(s_L, evt);
        return false;
    }
    bool res = lua_toboolean(s_L, -1) != 0;
    lua_pop(s_L, 1);
    return res;
}

} // namespace


std::string makeGameSavePath(std::string epPath, std::string saveFile);

static std::string getCpSavePathForWorld(const std::string& worldFilePath, int saveSlot)
{
    if(saveSlot <= 0 || worldFilePath.empty()) return "";
    return makeGameSavePath(worldFilePath, fmt::sprintf_ne("xtech_cp_%d.txt", saveSlot));
}

static void writeCpFile(const std::string& worldFilePath, int saveSlot)
{
    if(TestLevel || LevelEditor || GameMenu || GameOutro || saveSlot <= 0) return;
    std::string path = getCpSavePathForWorld(worldFilePath, saveSlot);
    if(path.empty()) return;
    std::string data;
    for(int c = 1; c <= 5; ++c)
    {
        data += s_charCustomPowerup[c] + "\n"
             + std::to_string(s_charCustomItemId[c]) + "\n"
             + std::to_string(s_charState[c]) + "\n"
             + std::to_string(s_charHeldBonus[c]) + "\n";
    }
    if(!s_smb3Inventory.empty())
    {
        data += "INV:";
        for(size_t k = 0; k < s_smb3Inventory.size(); ++k)
        {
            if(k > 0) data += ",";
            data += std::to_string(s_smb3Inventory[k]);
        }
        data += "\n";
    }
    if(s_worldCloudActive)
        data += "CLOUD:1\n";
    FILE* fp = Files::utf8_fopen(path.c_str(), "wb");
    if(!fp) return;
    std::fwrite(data.data(), 1, data.size(), fp);
    std::fflush(fp);
    std::fclose(fp);
    AppPathManager::syncFs();
}

void saveCustomPowerupsToDisk()
{
    if(TestLevel || LevelEditor || GameMenu || GameOutro || selSave <= 0)
        return;
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        int ch = (int)Player[i].Character;
        if(ch >= 1 && ch <= 5)
        {
            if(Player[i].Dead || (Player[i].State <= 1 && s_sessionPowerup[i].empty())) { s_charCustomPowerup[ch].clear(); s_charCustomItemId[ch] = 0; }
            else { s_charCustomPowerup[ch] = s_sessionPowerup[i]; s_charCustomItemId[ch] = s_sessionItemId[i]; }
            s_charState[ch] = Player[i].Dead ? 1 : (int)Player[i].State;
            s_charHeldBonus[ch] = (int)Player[i].HeldBonus;
        }
    }
    if(selSave > 0 && selWorld >= 0 && selWorld < (int)SelectWorld.size() && !SelectWorld[selWorld].WorldFilePath.empty())
        writeCpFile(SelectWorld[selWorld].WorldFilePath, selSave);
}

std::string _xtech_get_custom_powerup(int slot) { return (slot >= 0 && slot < MAX_PLR_SLOTS) ? s_customPowerup[slot] : ""; }
int _xtech_get_custom_item(int slot) { return (slot >= 0 && slot < MAX_PLR_SLOTS) ? s_customPowerupItemId[slot] : 0; }
void _xtech_clear_custom(int slot) {
    if(slot >= 0 && slot < MAX_PLR_SLOTS) {
        s_sessionPowerup[slot].clear();
        s_sessionItemId[slot] = 0;
        if(slot >= 1 && slot <= numPlayers) {
            int ch = (int)Player[slot].Character;
            if(ch >= 1 && ch <= 5) { s_charCustomPowerup[ch].clear(); s_charCustomItemId[ch] = 0; }
        }
        s_customPowerup[slot].clear();
        s_customPowerupTexId[slot] = 0;
        s_customPowerupIniId[slot] = 0;
        s_customPowerupItemId[slot] = 0;
        s_hideSprite[slot] = false;
        saveCustomPowerupsToDisk();
    }
}

namespace LuaEngine
{


static bool dispatchGlobalEvent1(const char* evt, int arg1)
{
    if(!s_L) return false;
    lua_getglobal(s_L, "_XTechDispatchEvent");
    if(!lua_isfunction(s_L, -1)) { lua_pop(s_L, 1); return false; }
    lua_pushstring(s_L, evt);
    lua_pushinteger(s_L, arg1);
    if(lua_pcall(s_L, 2, 1, 0) != 0)
    {
        reportError(s_L, evt);
        return false;
    }
    bool res = lua_toboolean(s_L, -1) != 0;
    lua_pop(s_L, 1);
    return res;
}

void unload()
{
    s_loaded = false;
    s_tickCount = 0;
    s_npcCallbacks.clear();
    if(LevelEditor) { s_localNpcScanKey.clear(); s_npcIniRawCache.clear(); s_scriptIsEnemyOnly.clear(); }
    if(s_images.size() > 1280)
    {
        s_images.clear();
        s_imageCache.clear();
    }
    std::memset(s_blockLogicalId, 0, sizeof(s_blockLogicalId));
    s_freeSpawnedBlocks.clear();
    s_weakLava = false;
    s_deferredDraws.clear();
    s_playerCalibs.clear();
    s_uidToIdx.clear();
    for(int i = 0; i < MAX_PLR_SLOTS; ++i) { s_customPowerup[i].clear(); s_customPowerupTexId[i] = 0; s_customPowerupIniId[i] = 0; s_customPowerupItemId[i] = 0; s_hideSprite[i] = false; }
    for(int ch = 0; ch < MAX_SFX_CHANS; ++ch)
    {
        if(s_chanToken[ch] != 0)
        {
            Mix_HaltChannel(ch);
            s_chanToken[ch] = 0;
        }
    }
    if(s_customSfx.size() > 384)
    {
        for(auto& cs : s_customSfx)
            if(cs.chunk) Mix_FreeChunk(cs.chunk);
        s_customSfx.clear();
        s_customSfxCache.clear();
    }
    for(int i = 0; i < MAX_PLR_SLOTS; ++i)
    {
        s_plrDataRef[i] = XTECH_NOREF;
        s_plrMemExtra[i].clear();
        s_prevKeys[i] = KeyStatePrev();
    }
    for(int i = 0; i <= maxNPCs; ++i)
    {
        s_npcDataRef[i] = XTECH_NOREF;
        s_npcInited[i] = false;
        s_npcLastType[i] = 0;
        s_npcUid[i] = 0;
        s_npcMemExtra[i].clear();
        s_npcFloatAi1.erase(i);
        s_npcFloatAi2.erase(i);
        s_npcChuckInit[i] = false;
    }
    if(s_savedOrigPhys)
    {
        Physics.PlayerJumpHeight = s_origJumpHeight;
        Physics.PlayerJumpVelocity = s_origJumpVelocity;
        Physics.PlayerNPCJumpHeight = s_origNPCJumpHeight;
        Physics.PlayerHeadJumpHeight = s_origHeadJumpHeight;
        Physics.PlayerBlockJumpHeight = s_origBlockJumpHeight;
        Physics.PlayerGravity = s_origPlayerGrav;
        Physics.PlayerRunSpeed = s_origRunSpeed;
        Physics.PlayerWalkSpeed = s_origWalkSpeed;
        for(int c = 1; c <= 5; ++c)
            for(int st = 1; st <= 12 && st <= numStates; ++st)
            {
                Physics.PlayerWidth[c][st] = s_origPlrW[c][st];
                Physics.PlayerHeight[c][st] = s_origPlrH[c][st];
                Physics.PlayerDuckHeight[c][st] = s_origPlrDH[c][st];
            }
    }
    if(s_L)
    {
        lua_close(s_L);
        s_L = nullptr;
    }
    s_nextRefId = 0;
}


void onWorldLoad()
{
    s_anchorAnimActive = false;
    s_anchorAnimTick = 0;
    s_anchorTargetPath.clear();
    s_titleBoxPic.reset();
    s_titleBoxTried = false;
    s_cloudPic.reset();
    s_cloudTried = false;
    s_pendingWorldHammer = false;
    s_pendingHammerInvIdx = -1;
    s_pendingAnchorLevelPath.clear();
    s_entryDone = false;
    s_inLevelRestart = false;
    s_worldInvOpen = false;
    s_worldInvPrevDrop = true;
    s_worldInvPrevAltRun = true;
    s_worldInvPrevLeft = true;
    s_worldInvPrevRight = true;
    s_worldInvPrevJump = true;
    s_worldInvPrevAltJump = true;
    s_worldInvPrevStart = true;
    s_worldInvBlockEnter = false;
    unload();
    if(GameMenu || LevelEditor)
        return;

    s_L = lua_newstate(l_alloc, nullptr);
    if(!s_L) return;
    luaL_openlibs(s_L);
    registerAPI(s_L);

    // Load custom powerup definitions on World Map so icons & sprites work on World Map too!
    s_inWorldLoad = true;
    for(int id = std::min(firstCustomNPCType, 311); id <= maxNPCType; ++id)
        if(id >= firstCustomNPCType || id == 311 || id == 312) loadNpcScript(s_L, id);
    s_inWorldLoad = false;

    // Look for map.luau / map.lua in episode folder
    std::string mapScript = resolveFileAny("map.luau", false);
    if(mapScript.empty()) mapScript = resolveFileAny("map.lua", false);

    bool mapLoaded = false;
    if(!mapScript.empty())
    {
        if(compileAndPushChunk(s_L, mapScript, "map"))
        {
            if(lua_pcall(s_L, 0, 0, 0) != 0)
                reportError(s_L, "map");
            else
                mapLoaded = true;
        }
    }

    // Restore custom powerup textures if returning from level to World Map
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        std::string cpName = s_sessionPowerup[i];
        int cpItem = s_sessionItemId[i];
        int ch = (int)Player[i].Character;
        if(cpName.empty() && ch >= 1 && ch <= 5)
        {
            cpName = s_charCustomPowerup[ch];
            cpItem = s_charCustomItemId[ch];
        }
        if(!cpName.empty())
        {
            lua_getglobal(s_L, "_XTechRestorePowerup");
            if(lua_isfunction(s_L, -1))
            {
                lua_pushstring(s_L, cpName.c_str());
                lua_pushinteger(s_L, i);
                lua_pushinteger(s_L, cpItem);
                if(lua_pcall(s_L, 3, 0, 0) != 0)
                    reportError(s_L, "restoreWorldCP");
            }
            else lua_pop(s_L, 1);
        }
    }

    std::string curCp = (numPlayers >= 1) ? (!s_sessionPowerup[1].empty() ? s_sessionPowerup[1] : (Player[1].Character >= 1 && Player[1].Character <= 5 ? s_charCustomPowerup[Player[1].Character] : "")) : "";
    s_statusMsg = fmt::sprintf_ne("World Lua ON | map:%s%s%s", mapLoaded ? "YES" : "NO", curCp.empty() ? "" : " | CP:", curCp.c_str());
    s_statusTimer = 180;
    s_loaded = true;
    dispatchGlobalEvent("onStart");
    callGlobalVoid("onStart");
}

void onLevelLoad()
{
    if(!s_savedOrigPhys)
    {
        s_origJumpHeight = Physics.PlayerJumpHeight;
        s_origJumpVelocity = Physics.PlayerJumpVelocity;
        s_origNPCJumpHeight = Physics.PlayerNPCJumpHeight;
        s_origHeadJumpHeight = Physics.PlayerHeadJumpHeight;
        s_origBlockJumpHeight = Physics.PlayerBlockJumpHeight;
        s_origPlayerGrav = Physics.PlayerGravity;
        s_origRunSpeed = Physics.PlayerRunSpeed;
        s_origWalkSpeed = Physics.PlayerWalkSpeed;
        for(int c = 1; c <= 5; ++c)
            for(int st = 1; st <= 12 && st <= numStates; ++st)
            {
                s_origPlrW[c][st] = Physics.PlayerWidth[c][st];
                s_origPlrH[c][st] = Physics.PlayerHeight[c][st];
                s_origPlrDH[c][st] = Physics.PlayerDuckHeight[c][st];
            }
        s_savedOrigPhys = true;
    }
    unload();
    if(GameMenu || LevelEditor || GameOutro)
        return;

    s_L = lua_newstate(l_alloc, nullptr);
    if(!s_L) return;
    luaL_openlibs(s_L);
    registerAPI(s_L);



    // Scan ALL custom NPCs (313..1000) quickly via DirListCI / resolveFileAny
    int npcScriptsLoaded = 0;
    for(int id = std::min(firstCustomNPCType, 311); id <= maxNPCType; ++id)
    {
        if(id < firstCustomNPCType && id != 311 && id != 312) continue;
        if(loadNpcScript(s_L, id))
            npcScriptsLoaded++;
    }

    // Load luna.luau / luna.lua (episode or level folder)
    std::string mainScript = resolveFileAny("luna.luau", false);
    if(mainScript.empty()) mainScript = resolveFileAny("luna.lua", false);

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

    // Isolate Editor Test (TestLevel) completely from Episode powerups, and restore entry snapshot on Restart Level
    if(TestLevel)
    {
        for(int i = 0; i < MAX_PLR_SLOTS; ++i)
        {
            s_sessionPowerup[i].clear();
            s_sessionItemId[i] = 0;
            s_lastWatchCp[i].clear();
        }
        s_entryDone = false;
        s_inLevelRestart = false;
    }
    else if(s_inLevelRestart && s_entryDone)
    {
        for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
        {
            s_sessionPowerup[i] = s_entryPowerup[i];
            s_sessionItemId[i] = s_entryItemId[i];
            if(Checkpoint.empty() && s_entryState[i] >= 1 && s_entryState[i] <= numStates)
                Player[i].State = (uint8_t)s_entryState[i];
        }
        s_inLevelRestart = false;
    }
    else if(!s_entryDone)
    {
        for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
        {
            int ch = (int)Player[i].Character;
            std::string ep = s_sessionPowerup[i];
            int ei = s_sessionItemId[i];
            if(ep.empty() && ch >= 1 && ch <= 5) { ep = s_charCustomPowerup[ch]; ei = s_charCustomItemId[ch]; }
            s_entryPowerup[i] = ep;
            s_entryItemId[i] = ei;
            s_entryState[i] = (int)Player[i].State;
        }
        s_entryDone = true;
    }

    // Restore active custom powerup from session / character save cache!
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        std::string cpName = TestLevel ? std::string("") : s_sessionPowerup[i];
        int cpItem = TestLevel ? 0 : s_sessionItemId[i];
        int ch = (int)Player[i].Character;
        if(!TestLevel && cpName.empty() && ch >= 1 && ch <= 5)
        {
            cpName = s_charCustomPowerup[ch];
            cpItem = s_charCustomItemId[ch];
        }
        if(!cpName.empty())
        {
            lua_getglobal(s_L, "_XTechRestorePowerup");
            if(lua_isfunction(s_L, -1))
            {
                lua_pushstring(s_L, cpName.c_str());
                lua_pushinteger(s_L, i);
                lua_pushinteger(s_L, cpItem);
                if(lua_pcall(s_L, 3, 0, 0) != 0)
                    reportError(s_L, "restoreSessCP");
                s_lastWatchState[i] = (int)Player[i].State;
                s_lastWatchHeld[i] = (int)Player[i].HeldBonus;
                s_lastWatchCp[i] = s_sessionPowerup[i];
            }
            else lua_pop(s_L, 1);
        }
    }
    if(s_pendingStarman && numPlayers >= 1)
    {
        Player[1].InvincibilityTime = 600;
        s_pendingStarman = false;
    }
        s_statusMsg = fmt::sprintf_ne("Lua ON | luna:%s | NPCs:%d | INI:%d", lunaLoaded ? "YES" : "NO", npcScriptsLoaded, (int)s_playerCalibs.size());
    s_statusTimer = 180;
    if(s_L)
    {
        lua_getglobal(s_L, "_XTechRebuildPowerupList");
        if(lua_isfunction(s_L, -1)) { if(lua_pcall(s_L, 0, 0, 0) != 0) lua_pop(s_L, 1); }
        else lua_pop(s_L, 1);
    }
    s_loaded = true;
    dispatchGlobalEvent("onStart");
    callGlobalVoid("onStart");
}

void onTick()
{
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        const auto& c = Player[i].Controls;
        auto& raw = s_rawKeys[i];
        raw.left = c.Left; raw.right = c.Right; raw.up = c.Up; raw.down = c.Down;
        raw.jump = c.Jump; raw.altJump = c.AltJump; raw.run = c.Run; raw.altRun = c.AltRun;
        raw.drop = c.Drop; raw.start = c.Start;
    }
    if(GameMenu || LevelEditor || GameOutro)
    {
        if(s_L) unload();
        for(int i = 0; i < MAX_PLR_SLOTS; ++i)
        {
            if(LevelEditor || GameMenu) { s_sessionPowerup[i].clear(); s_sessionItemId[i] = 0; s_lastWatchCp[i].clear(); }
            s_customPowerup[i].clear();
            s_customPowerupTexId[i] = 0;
        s_customPowerupIniId[i] = 0;
        s_customPowerupItemId[i] = 0;
            s_hideSprite[i] = false;
        }
        return;
    }
    if(!s_loaded)
    {
        s_grabSideEnabled = true; s_grabTopEnabled = true; s_grabShellEnabled = true;
        Sound_ResetLuaMuted();
        for(auto& w : s_plrWeights) w.clear();
        onLevelLoad();
    }
    if(!s_L) return;

    s_tickCount++;
    if(s_errorTimer > 0) s_errorTimer--;
    if(s_statusTimer > 0) s_statusTimer--;

    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        if(Player[i].Dead)
            onPlayerKill(i);
    }

    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i) s_prevFireCD[i] = Player[i].FireBallCD;
    dispatchGlobalEvent("onInputUpdate");
    dispatchGlobalEvent("onTick");
    callGlobalVoid("onTick");
}

void onTickEnd()
{
    if(!s_L || GameMenu || LevelEditor || GameOutro)
        return;

    // Run onTickEndNPC for custom NPCs
    for(int i = 1; i <= numNPCs; ++i)
    {
        if(!NPC[i].Active || NPC[i].Killed != 0 || NPC[i].Hidden) continue;
        int id = (int)NPC[i].Type;
        auto it = s_npcCallbacks.find(id);
        if(it != s_npcCallbacks.end() && it->second.onTickEnd != XTECH_NOREF)
        {
            refGet(s_L, it->second.onTickEnd);
            pushNPC(s_L, i);
            if(lua_pcall(s_L, 1, 0, 0) != 0)
                reportError(s_L, "onTickEndNPC");
        }
    }

    dispatchGlobalEvent("onTickEnd");
    callGlobalVoid("onTickEnd");

    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        if(s_prevFireCD[i] > 0 && Player[i].FireBallCD == s_prevFireCD[i]) Player[i].FireBallCD--;
        if(s_shootAnimTimer[i] > 0)
        {
            if(!Player[i].Duck && Player[i].Mount == 0 && Player[i].Frame < 50 && Player[i].Frame > -50)
                Player[i].Frame = (s_shootAnimTimer[i] > 7) ? 11 : 12;
            s_shootAnimTimer[i]--;
        }
    }

    // Auto-persist State, HeldBonus (Inventory), and CustomPowerup immediately on any change
    if(numPlayers >= 1)
    {
        bool changed = false;
        for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
        {
            if(Player[i].Dead) continue;
            if((int)Player[i].State != s_lastWatchState[i] ||
               (int)Player[i].HeldBonus != s_lastWatchHeld[i] ||
               s_sessionPowerup[i] != s_lastWatchCp[i])
            {
                s_lastWatchState[i] = (int)Player[i].State;
                s_lastWatchHeld[i] = (int)Player[i].HeldBonus;
                s_lastWatchCp[i] = s_sessionPowerup[i];
                changed = true;
            }
        }
        if(changed)
            saveCustomPowerupsToDisk();
    }

    // Update previous key state at end of frame so KEYS_PRESSED lasts exactly 1 frame
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        const auto& c = Player[i].Controls;
        auto& prev = s_prevKeys[i];
        prev.left = c.Left; prev.right = c.Right; prev.up = c.Up; prev.down = c.Down;
        prev.jump = c.Jump; prev.altJump = c.AltJump; prev.run = c.Run; prev.altRun = c.AltRun;
        prev.drop = c.Drop; prev.start = c.Start;
    }
}

void onDraw()
{
    if(!s_L || GameMenu || LevelEditor || GameOutro)
    {
        s_deferredDraws.clear();
        return;
    }

    // Flush >= -25 priority overlays queued during onPreDrawPlayer (Propeller, Rock, FlyingStar, Cape frontFacing)
    for(const auto& dd : s_deferredDraws)
    {
        if(dd.isTextured && dd.texId >= 1 && dd.texId <= (int)s_images.size() && s_images[dd.texId - 1]->inited)
            XRender::renderTextureScaleEx(dd.x, dd.y, dd.w, dd.h, *s_images[dd.texId - 1], dd.sx, dd.sy, dd.sw, dd.sh, (int16_t)dd.rot, nullptr, dd.flip, dd.col);
        else if(!dd.isTextured)
            XRender::renderRect(dd.x, dd.y, dd.w, dd.h, dd.col, true);
    }
    s_deferredDraws.clear();

    // Mark players whose onDrawPowerup already ran during onPreDrawPlayer so it never runs twice
    lua_newtable(s_L);
    for(int i = 1; i < MAX_PLR_SLOTS; ++i)
    {
        if(s_drewPowerupThisFrame[i])
        {
            lua_pushboolean(s_L, 1);
            lua_rawseti(s_L, -2, i);
            s_drewPowerupThisFrame[i] = false;
        }
    }
    lua_setglobal(s_L, "_XTechSkipDrawPlr");

    dispatchGlobalEvent("onCameraUpdate");
    dispatchGlobalEvent("onDraw");
    dispatchGlobalEvent1("onCameraDraw", 1);
    callGlobalVoid("onDraw");
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i) { if(s_hideNextDraw[i] > 0) s_hideNextDraw[i]--; }
    if(s_statusTimer > 0 && !s_statusMsg.empty())
        SuperPrint(s_statusMsg, 4, 16, 42, XTColor(110, 255, 130, 230));
    if(s_errorTimer > 0 && !s_lastError.empty())
        SuperPrint(s_lastError, 4, 16, 16, XTColor(255, 70, 70, 255));
}

bool hasCustomNpcScript(int id)
{
    return s_L && s_npcCallbacks.find(id) != s_npcCallbacks.end();
}

void onTickNPC(int npcIdx)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs || NPC[npcIdx].Killed != 0) return;
    int id = (int)NPC[npcIdx].Type;

    if(s_npcLastType[npcIdx] != id)
    {
        refFree(s_L, s_npcDataRef[npcIdx]);
        s_npcMemExtra[npcIdx].clear();
        s_npcFloatAi1.erase(npcIdx);
        s_npcFloatAi2.erase(npcIdx);
        s_npcChuckInit[npcIdx] = false;
        s_npcInited[npcIdx] = false;
        s_npcLastType[npcIdx] = id;
        s_npcUid[npcIdx] = ++s_nextNpcUid;
        s_uidToIdx[s_npcUid[npcIdx]] = npcIdx;
    }

    auto it = s_npcCallbacks.find(id);
    if(it == s_npcCallbacks.end())
        return;

    auto& n = NPC[npcIdx];
    auto& cb = it->second;

    if(!s_npcInited[npcIdx])
    {
        s_npcInited[npcIdx] = true;
        if(n.Direction == 0) n.Direction = -1;
        if(isChuckEnemyId(id) && !s_npcChuckInit[npcIdx]) { s_npcChuckInit[npcIdx] = true; if(n.Special <= 0) { n.Special = 3; s_npcFloatAi1[npcIdx] = 3.0; } }
        if(id == 323 && n.Special2 == 0) n.Special2 = 4;

        if(cb.onInit != XTECH_NOREF)
        {
            refGet(s_L, cb.onInit);
            pushNPC(s_L, npcIdx);
            if(lua_pcall(s_L, 1, 0, 0) != 0)
                reportError(s_L, "onInitNPC");
        }
    }



    if(cb.isWalker && !cb.dontMove && (cb.powerup || !cb.luaHandlesSpeed || (cb.onTick == XTECH_NOREF && cb.onTickEnd == XTECH_NOREF)) && n.HoldingPlayer == 0 && n.Effect == NPCEFF_NORMAL && n.Killed == 0)
    {
        if(n.TurnAround) { n.Direction = -n.Direction; n.TurnAround = false; }
        if(n.Direction == 0) n.Direction = 1;
        n.Location.SpeedX = dToNum(cb.speed * 1.2 * (double)n.Direction);
    }
    if(cb.onTick != XTECH_NOREF)
    {
        refGet(s_L, cb.onTick);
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

    if(!(NPC[npcIdx].Effect == NPCEFF_DROP_ITEM && NPC[npcIdx].Effect3 != 0) &&
       NPC[npcIdx].CantHurtPlayer != plrIdx &&
       (it->second.powerup || it->second.isInteractable || NPCTraits[id].IsABonus))
    {
        if(onCollectNPC(npcIdx, plrIdx))
            return true;
    }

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
    if(handled) return true;

    // Fallback: if it's a registered powerup item, collect it automatically!
    if(it->second.powerup || NPCTraits[id].IsABonus)
    {
        Player[plrIdx].State = 2; // Big Mario state
        SizeCheck(Player[plrIdx]);
        NPC[npcIdx].Killed = 9;
        NPCQueues::Killed.push_back(npcIdx);
        PlaySoundSpatial(SFX_GotItem, NPC[npcIdx].Location);
        return true;
    }
    return false;
}

bool onHarmNPC(int npcIdx, int reason, int culprit)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return false;
    int chuckId = (int)NPC[npcIdx].Type;
    if(isChuckEnemyId(chuckId) && !s_npcChuckInit[npcIdx]) {
        s_npcChuckInit[npcIdx] = true;
        if(NPC[npcIdx].Special <= 0) { NPC[npcIdx].Special = 3; s_npcFloatAi1[npcIdx] = 3.0; }
    }
    if(isChuckEnemyId(chuckId) && reason == 7) { PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location); return true; }
    if(isChuckEnemyId(chuckId) && (reason == 3 || reason == 4 || reason == 5) && culprit >= 1 && culprit <= numNPCs && NPC[culprit].Type == NPCID_PLR_FIREBALL) { PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location); return true; }
    if(chuckId == 807) {
        if(reason == 7) { PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location); return true; }
        if((reason == 3 || reason == 4 || reason == 5) && culprit >= 1 && culprit <= numNPCs) {
            int ct = (int)NPC[culprit].Type;
            if(ct == NPCID_PLR_FIREBALL || ct == NPCID_PET_FIRE || ct == NPCID_PLR_ICEBALL || ct == 754 || ct == 864 || ct == 889) {
                PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location);
                return true;
            }
        }
    }
    int id = (int)NPC[npcIdx].Type;
    auto it = s_npcCallbacks.find(id);
    bool isCustomEnemy = ((id >= firstCustomNPCType || it != s_npcCallbacks.end()) && !NPCTraits[id].IsABonus);
    if(isCustomEnemy)
    {
        if(id == 322 || NPC[npcIdx].Killed != 0) return true;
        if(reason == 9)
        {
            NPC[npcIdx].Killed = 9;
            NPCQueues::Killed.push_back(npcIdx);
            return true;
        }
        // Respect NoIceBall and let Iceball freeze pass through to NPCHit
        if((reason == 3 || reason == 4 || reason == 5) && culprit >= 1 && culprit <= numNPCs && NPC[culprit].Type == NPCID_PLR_ICEBALL)
        {
            if(NPCTraits[id].NoIceBall || isChuckEnemyId(id)) { PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location); return true; }
            return false;
        }
        bool isNpcBlock = (NPCTraits[id].IsABlock || NPCTraits[id].MovesPlayer || NPCTraits[id].CanWalkOn);
        bool isUnhittable = (it != s_npcCallbacks.end() && it->second.unhittable);
        bool hasExplicitHarm = (it != s_npcCallbacks.end() && it->second.hasHarmTypes);
        if(isUnhittable || NPC[npcIdx].Inert || (!hasExplicitHarm && (isNpcBlock || NPCTraits[id].WontHurt || (it != s_npcCallbacks.end() && it->second.isInteractable))))
            return true;

        // Respect NoFireBall on Fireball hits before Lua onNPCHarm
        if((reason == 3 || reason == 4 || reason == 5) && NPCTraits[id].NoFireBall)
        {
            int ct = (culprit >= 1 && culprit <= numNPCs) ? (int)NPC[culprit].Type : 0;
            if(culprit <= 0 || ct == NPCID_PLR_FIREBALL || ct == NPCID_PET_FIRE || ct == 754 || ct == 755 || ct == 789 || ct == 889 || ct == 900)
            {
                PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location);
                return true;
            }
        }

        int checkReason = (reason == 1 && culprit >= 1 && culprit <= numPlayers && Player[culprit].SpinJump) ? 8 : reason;
        if(hasExplicitHarm)
        {
            const auto& cb = it->second;
            bool allow = true;
            if(checkReason == 1) allow = cb.canJumpHarm;
            else if(checkReason == 2) allow = cb.canBelowHarm;
            else if(checkReason == 3) allow = cb.canProjHarm;
            else if(checkReason == 4) allow = cb.canProjUsedHarm;
            else if(checkReason == 5) allow = cb.canHeldHarm;
            else if(checkReason == 8) allow = cb.canSpinHarm;
            else if(checkReason == 7) allow = cb.canTailHarm;
            else if(checkReason == 10 || checkReason == 11) allow = cb.canSwordHarm;
            if(!allow) return true;
        }
    }

    int passReason = (isChuckEnemyId(chuckId) && reason == 7) ? 1 : reason;
    int passCulprit = (isChuckEnemyId(chuckId) && reason == 7 && (culprit < 1 || culprit > numPlayers)) ? 1 : culprit;

    lua_getglobal(s_L, "_XTechGlobalEvents");
    if(lua_istable(s_L, -1))
    {
        lua_getfield(s_L, -1, "onNPCHarm");
        if(lua_istable(s_L, -1))
        {
            int len = (int)lua_objlen(s_L, -1);
            bool cancelled = false;
            for(int i = 1; i <= len; ++i)
            {
                lua_rawgeti(s_L, -1, i);
                if(lua_isfunction(s_L, -1))
                {
                    lua_newtable(s_L);
                    lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
                    lua_pushvalue(s_L, -1); // keep token copy
                    lua_insert(s_L, -3);    // stack: tok_copy, fn, tok
                    pushNPC(s_L, npcIdx);
                    int luaReason = (passReason == 1 && passCulprit >= 1 && passCulprit <= numPlayers && Player[passCulprit].SpinJump) ? 8 : passReason;
                    lua_pushinteger(s_L, luaReason);
                    if((passReason == 1 || passReason == 7 || passReason == 8 || passReason == 10) && passCulprit >= 1 && passCulprit <= numPlayers)
                        pushPlayer(s_L, passCulprit);
                    else if((passReason == 3 || passReason == 4 || passReason == 5) && passCulprit >= 1 && passCulprit <= numNPCs)
                        pushNPC(s_L, passCulprit);
                    else
                        lua_pushnil(s_L);
                    if(lua_pcall(s_L, 4, 0, 0) != 0)
                    {
                        reportError(s_L, "onNPCHarm");
                        lua_pop(s_L, 1);
                    }
                    else
                    {
                        lua_getfield(s_L, -1, "cancelled");
                        if(lua_toboolean(s_L, -1)) cancelled = true;
                        lua_pop(s_L, 2);
                    }
                }
                else
                    lua_pop(s_L, 1);
            }
            if(cancelled) { lua_pop(s_L, 2); return true; }
        }
        lua_pop(s_L, 1);
    }
    lua_pop(s_L, 1);
    if(it != s_npcCallbacks.end() && it->second.onHarm != XTECH_NOREF)
    {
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
        if(cancel) return true;
    }

    // Default kill handling for Custom Enemies (313..1000) so stomping / fireballs kill them cleanly
    if(isCustomEnemy)
    {
        NPC[npcIdx].Killed = (vbint_t)reason;
        NPCQueues::Killed.push_back(npcIdx);
        if(reason == 1 || reason == 8)
            PlaySoundSpatial(SFX_Stomp, NPC[npcIdx].Location);
        else if(reason == 6)
            PlaySoundSpatial(SFX_Lava, NPC[npcIdx].Location);
        else
            PlaySoundSpatial(SFX_ShellHit, NPC[npcIdx].Location);
        MoreScore(NPCTraits[id].Score, NPC[npcIdx].Location);
        return true;
    }

    return false;
}

void onDrawNPC(int npcIdx)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs || NPC[npcIdx].Killed != 0) return;
    int id = (int)NPC[npcIdx].Type;
    auto it = s_npcCallbacks.find(id);
    if(it != s_npcCallbacks.end() && it->second.onDraw != XTECH_NOREF)
    {
        refGet(s_L, it->second.onDraw);
        pushNPC(s_L, npcIdx);
        if(lua_pcall(s_L, 1, 0, 0) != 0)
            reportError(s_L, "onDrawNPC");
    }
}

bool onKillNPC(int npcIdx, int reason)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs) return false;
    lua_newtable(s_L);
    int evtIdx = lua_gettop(s_L);
    lua_getglobal(s_L, "_XTechDispatchEvent");
    if(lua_isfunction(s_L, -1))
    {
        lua_pushstring(s_L, "onNPCKill");
        lua_pushvalue(s_L, evtIdx);
        pushNPC(s_L, npcIdx);
        lua_pushinteger(s_L, reason);
        lua_pushnil(s_L);
        if(lua_pcall(s_L, 5, 1, 0) != 0)
            reportError(s_L, "onNPCKill");
        else
            lua_pop(s_L, 1);
    }
    else
        lua_pop(s_L, 1);
    lua_getfield(s_L, evtIdx, "cancelled");
    bool cancelled = (lua_toboolean(s_L, -1) != 0);
    lua_pop(s_L, 2);
    if(cancelled) return true;

    int id = (int)NPC[npcIdx].Type;
    if(id == 864 && reason == 9)
    {
        const auto& nl = NPC[npcIdx].Location;
        double nx1 = numToD(nl.X), ny1 = numToD(nl.Y), nx2 = nx1 + numToD(nl.Width), ny2 = ny1 + numToD(nl.Height);
        for(int pi = 1; pi <= numPlayers; ++pi)
        {
            const auto& pl = Player[pi];
            if(pl.Dead || pl.TimeToLive > 0 || pl.Immune > 0 || pl.Effect != PLREFF_NORMAL) continue;
            double px1 = numToD(pl.Location.X), py1 = numToD(pl.Location.Y), px2 = px1 + numToD(pl.Location.Width), py2 = py1 + numToD(pl.Location.Height);
            if(px1 < nx2 && px2 > nx1 && py1 < ny2 && py2 > ny1)
                PlayerHurt(pi);
        }
    }
    auto it = s_npcCallbacks.find(id);
    if(it != s_npcCallbacks.end() && it->second.onKill != XTECH_NOREF)
    {
        refGet(s_L, it->second.onKill);
        pushNPC(s_L, npcIdx);
        lua_pushinteger(s_L, reason);
        if(lua_pcall(s_L, 2, 0, 0) != 0)
            reportError(s_L, "onKillNPC");
    }
    lua_getglobal(s_L, "_XTechDispatchEvent");
    if(lua_isfunction(s_L, -1))
    {
        lua_pushstring(s_L, "onPostNPCKill");
        pushNPC(s_L, npcIdx);
        lua_pushinteger(s_L, reason);
        if(lua_pcall(s_L, 3, 1, 0) != 0)
            reportError(s_L, "onPostNPCKill");
        else
            lua_pop(s_L, 1);
    }
    else
        lua_pop(s_L, 1);
    if(s_npcUid[npcIdx] != 0) s_uidToIdx.erase(s_npcUid[npcIdx]);
    s_npcUid[npcIdx] = 0;
    refFree(s_L, s_npcDataRef[npcIdx]);
    s_npcMemExtra[npcIdx].clear();
    s_npcFloatAi1.erase(npcIdx);
    s_npcFloatAi2.erase(npcIdx);
    s_npcChuckInit[npcIdx] = false;
    s_npcInited[npcIdx] = false;
    s_npcLastType[npcIdx] = 0;
    return false;
}


void onPreDrawPlayer(Player_t& p, int Z)
{
    if(!s_L || Z != 1 || GameMenu || LevelEditor || GameOutro) return;
    int plrIdx = 1;
    for(int i = 1; i <= numPlayers; ++i)
    {
        if(&Player[i] == &p) { plrIdx = i; break; }
    }
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    if(s_drewPowerupThisFrame[slot]) return;
    s_drewPowerupThisFrame[slot] = true;

    s_inPreDrawPlayer = true;
    lua_getglobal(s_L, "_XTechPowerupsDrawForPlayer");
    if(lua_isfunction(s_L, -1))
    {
        lua_pushinteger(s_L, plrIdx);
        if(lua_pcall(s_L, 1, 0, 0) != 0)
            reportError(s_L, "preDrawPowerup");
    }
    else
        lua_pop(s_L, 1);
    s_inPreDrawPlayer = false;
}

bool isWeakLava()
{
    return s_weakLava;
}

bool onPlayerLavaHarm(int plrIdx)
{
    if(!s_L || plrIdx < 1 || plrIdx > numPlayers) return false;
    bool cancelled = false;
    lua_getglobal(s_L, "_XTechGlobalEvents");
    if(lua_istable(s_L, -1))
    {
        lua_getfield(s_L, -1, "onPlayerHarm");
        if(lua_istable(s_L, -1))
        {
            int len = (int)lua_objlen(s_L, -1);
            for(int i = 1; i <= len; ++i)
            {
                lua_rawgeti(s_L, -1, i);
                if(lua_isfunction(s_L, -1))
                {
                    lua_newtable(s_L);
                    lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
                    lua_pushvalue(s_L, -1);
                    lua_insert(s_L, -3);
                    pushPlayer(s_L, plrIdx);
                    if(lua_pcall(s_L, 2, 0, 0) != 0)
                    {
                        reportError(s_L, "onPlayerLavaHarm");
                        lua_pop(s_L, 1);
                    }
                    else
                    {
                        lua_getfield(s_L, -1, "cancelled");
                        if(lua_toboolean(s_L, -1)) cancelled = true;
                        lua_pop(s_L, 2);
                    }
                }
                else lua_pop(s_L, 1);
            }
        }
        lua_pop(s_L, 1);
    }
    lua_pop(s_L, 1);
    return cancelled;
}

bool isBlockCustomInvisible(int blockIdx)
{
    return (blockIdx >= 1 && blockIdx <= maxBlocks && s_blockLogicalId[blockIdx] > maxBlockType);
}

bool getCustomPlayerHitbox(const Player_t& p, int& w, int& h, int& dh)
{
    int plrIdx = 0;
    for(int i = 1; i <= numPlayers; ++i)
        if(&Player[i] == &p) { plrIdx = i; break; }
    if(plrIdx < 1 || plrIdx >= MAX_PLR_SLOTS || p.State != 1) return false;
    int iniId = s_customPowerupIniId[plrIdx];
    if(iniId < 1 || iniId > (int)s_playerCalibs.size()) return false;
    const auto& cal = s_playerCalibs[iniId - 1];
    if(cal.width <= 0 || cal.height <= 0) return false;
    w = cal.width; h = cal.height;
    dh = (cal.height_duck > 0) ? cal.height_duck : cal.height;
    return true;
}
bool canGrabSide() { return s_grabSideEnabled; }
bool canGrabTop() { return s_grabTopEnabled; }
bool canGrabShell() { return s_grabShellEnabled; }
bool onCollectNPC(int npcIdx, int plrIdx)
{
    if(!s_L || npcIdx < 1 || npcIdx > numNPCs || plrIdx < 1 || plrIdx > numPlayers) return false;
    if(NPC[npcIdx].Type == 864)
    {
        if(NPC[npcIdx].Killed == 0)
        {
            NPC[npcIdx].Killed = 9;
            NPCQueues::Killed.push_back(npcIdx);
        }
        return true;
    }
    bool cancelled = false;
    lua_getglobal(s_L, "_XTechGlobalEvents");
    if(lua_istable(s_L, -1))
    {
        lua_getfield(s_L, -1, "onNPCCollect");
        if(lua_istable(s_L, -1))
        {
            int len = (int)lua_objlen(s_L, -1);
            for(int i = 1; i <= len; ++i)
            {
                lua_rawgeti(s_L, -1, i);
                if(lua_isfunction(s_L, -1))
                {
                    lua_newtable(s_L);
                    lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
                    lua_pushvalue(s_L, -1); lua_insert(s_L, -3);
                    pushNPC(s_L, npcIdx);
                    pushPlayer(s_L, plrIdx);
                    if(lua_pcall(s_L, 3, 0, 0) != 0) { reportError(s_L, "onNPCCollect"); lua_pop(s_L, 1); }
                    else { lua_getfield(s_L, -1, "cancelled"); if(lua_toboolean(s_L, -1)) cancelled = true; lua_pop(s_L, 2); }
                    if(cancelled) break;
                }
                else lua_pop(s_L, 1);
            }
        }
        lua_pop(s_L, 1);
    }
    lua_pop(s_L, 1);

    if(!cancelled)
    {
        lua_getglobal(s_L, "onNPCCollect");
        if(lua_isfunction(s_L, -1))
        {
            lua_newtable(s_L);
            lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
            lua_pushvalue(s_L, -1); lua_insert(s_L, -3);
            pushNPC(s_L, npcIdx);
            pushPlayer(s_L, plrIdx);
            if(lua_pcall(s_L, 3, 0, 0) != 0) { reportError(s_L, "onNPCCollect"); lua_pop(s_L, 1); }
            else { lua_getfield(s_L, -1, "cancelled"); if(lua_toboolean(s_L, -1)) cancelled = true; lua_pop(s_L, 2); }
        }
        else
            lua_pop(s_L, 1);
    }

    return cancelled;
}
bool onBlockHit(int blkIdx, bool fromAbove, int plrIdx)
{
    if(!s_L || blkIdx < 1 || blkIdx > numBlock) return false;
    bool cancelled = false;
    lua_getglobal(s_L, "_XTechGlobalEvents");
    if(lua_istable(s_L, -1))
    {
        lua_getfield(s_L, -1, "onBlockHit");
        if(lua_istable(s_L, -1))
        {
            int len = (int)lua_objlen(s_L, -1);
            for(int i = 1; i <= len; ++i)
            {
                lua_rawgeti(s_L, -1, i);
                if(lua_isfunction(s_L, -1))
                {
                    lua_newtable(s_L);
                    lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
                    lua_pushvalue(s_L, -1); lua_insert(s_L, -3);
                    pushBlock(s_L, blkIdx);
                    lua_pushboolean(s_L, fromAbove ? 1 : 0);
                    if(plrIdx >= 1 && plrIdx <= numPlayers) pushPlayer(s_L, plrIdx); else lua_pushnil(s_L);
                    if(lua_pcall(s_L, 4, 0, 0) != 0) { reportError(s_L, "onBlockHit"); lua_pop(s_L, 1); }
                    else { lua_getfield(s_L, -1, "cancelled"); if(lua_toboolean(s_L, -1)) cancelled = true; lua_pop(s_L, 2); }
                    if(cancelled) break;
                }
                else lua_pop(s_L, 1);
            }
        }
        lua_pop(s_L, 1);
    }
    lua_pop(s_L, 1);
    return cancelled;
}
void onPlayerKill(int plrIdx)
{
    if(plrIdx < 1 || plrIdx >= MAX_PLR_SLOTS) return;
    bool hadAny = !s_sessionPowerup[plrIdx].empty() || !s_customPowerup[plrIdx].empty() || s_sessionItemId[plrIdx] != 0;
    s_sessionPowerup[plrIdx].clear();
    s_sessionItemId[plrIdx] = 0;
    s_customPowerup[plrIdx].clear();
    s_customPowerupTexId[plrIdx] = 0;
    s_customPowerupIniId[plrIdx] = 0;
    s_customPowerupItemId[plrIdx] = 0;
    s_hideSprite[plrIdx] = false;
    s_lastWatchState[plrIdx] = 1;
    s_lastWatchCp[plrIdx].clear();
    int ch = (int)Player[plrIdx].Character;
    if(ch >= 1 && ch <= 5)
    {
        if(!s_charCustomPowerup[ch].empty() || s_charCustomItemId[ch] != 0) hadAny = true;
        s_charCustomPowerup[ch].clear();
        s_charCustomItemId[ch] = 0;
        s_charState[ch] = 1;
    }
    if(hadAny) saveCustomPowerupsToDisk();
}
bool hasCustomPowerup(int plrIdx, const char* name)
{
    if(!s_L || !name) return false;
    int slot = plrIdx;
    int maxSlots = (int)(sizeof(s_customPowerup) / sizeof(s_customPowerup[0]));
    if(slot < 0 || slot >= maxSlots) return false;
    return s_customPowerup[slot] == name;
}
bool hasAnyCustomPowerup(int plrIdx)
{
    if(!s_L) return false;
    int slot = plrIdx;
    int maxSlots = (int)(sizeof(s_customPowerup) / sizeof(s_customPowerup[0]));
    if(slot < 0 || slot >= maxSlots) return false;
    return !s_customPowerup[slot].empty();
}

bool onPlayerHurt(int plrIdx)
{
    if(!s_L) return false;

    lua_getglobal(s_L, "_XTechGlobalEvents");
    if(lua_istable(s_L, -1))
    {
        lua_getfield(s_L, -1, "onPlayerHarm");
        if(lua_istable(s_L, -1))
        {
            int len = (int)lua_objlen(s_L, -1);
            for(int i = 1; i <= len; ++i)
            {
                lua_rawgeti(s_L, -1, i);
                if(lua_isfunction(s_L, -1))
                {
                    lua_newtable(s_L);
                    lua_pushboolean(s_L, 0); lua_setfield(s_L, -2, "cancelled");
                    lua_pushvalue(s_L, -2);
                    lua_pushvalue(s_L, -2);
                    pushPlayer(s_L, plrIdx);
                    bool cancelled = false;
                    if(lua_pcall(s_L, 2, 0, 0) != 0)
                        reportError(s_L, "onPlayerHarm");
                    else
                    {
                        lua_getfield(s_L, -1, "cancelled");
                        cancelled = (lua_toboolean(s_L, -1) != 0);
                        lua_pop(s_L, 1);
                    }
                    lua_pop(s_L, 2); // pop event, fn
                    if(cancelled)
                    {
                        lua_pop(s_L, 2); // pop onPlayerHarm, _XTechGlobalEvents
                        return true;
                    }
                }
                else
                    lua_pop(s_L, 1);
            }
        }
        lua_pop(s_L, 1);
    }
    lua_pop(s_L, 1);

    lua_getglobal(s_L, "_XTechDispatchEvent");
    if(lua_isfunction(s_L, -1))
    {
        lua_pushstring(s_L, "onPlayerHurt");
        pushPlayer(s_L, plrIdx);
        if(lua_pcall(s_L, 2, 1, 0) != 0)
            reportError(s_L, "onPlayerHurt");
        else
        {
            bool cancel = lua_toboolean(s_L, -1) != 0;
            lua_pop(s_L, 1);
            if(cancel) return true;
        }
    }
    else
        lua_pop(s_L, 1);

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

StdPicture* getCustomPlayerTexture(Player_t& p)
{
    int plrIdx = 1;
    for(int i = 1; i <= numPlayers; ++i)
    {
        if(&Player[i] == &p) { plrIdx = i; break; }
    }
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    int texId = s_customPowerupTexId[slot];
    if(texId >= 1 && texId <= (int)s_images.size())
        return s_images[texId - 1].get();
    return nullptr;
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
    bool skipVanilla = s_hideSprite[slot] || (s_hideNextDraw[slot] > 0) || (p.Frame >= 50 || p.Frame <= -50);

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


void adjustCustomPlayerOffset(Player_t& p, int& offX, int& offY)
{
    int plrIdx = 1;
    for(int i = 1; i <= numPlayers; ++i)
    {
        if(&Player[i] == &p) { plrIdx = i; break; }
    }
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    int iniId = s_customPowerupIniId[slot];
    if(iniId < 1 || iniId > (int)s_playerCalibs.size()) return;
    const auto& cal = s_playerCalibs[iniId - 1];
    int cell = (int)(p.Frame * p.Direction + 49);
    int col = cell / 10;
    int row = cell % 10;
    int key = col * 10 + row;
    auto it = cal.frames.find(key);
    if(it != cal.frames.end() && it->second.valid)
    {
        offX = -it->second.offX;
        int standH = (cal.height > 0 ? cal.height : 60);
        bool useDuckH = p.Duck || (it->second.duck && cal.height_duck > 0 && (it->second.offY + standH) > 95);
        int frameH = useDuckH ? (cal.height_duck > 0 ? cal.height_duck : 30) : standH;
        offY = (int)numToD(p.Location.Height) - (it->second.offY + frameH);
    }
}

void onVanillaTouchBonusEnd(int plrIdx, int npcType)
{
    if(!s_L || plrIdx < 1 || plrIdx > numPlayers) return;
    int slot = (plrIdx < MAX_PLR_SLOTS) ? plrIdx : 0;
    if(s_customPowerup[slot].empty()) return;

    bool isTransformPowerup = (
        npcType == NPCID_FIRE_POWER_S3 || npcType == NPCID_FIRE_POWER_S1 || npcType == NPCID_FIRE_POWER_S4 ||
        npcType == NPCID_LEAF_POWER || npcType == NPCID_STATUE_POWER || npcType == NPCID_HEAVY_POWER ||
        npcType == NPCID_ICE_POWER_S3 || npcType == NPCID_ICE_POWER_S4 ||
        npcType == NPCID_AQUATIC_POWER || npcType == NPCID_POLAR_POWER ||
        npcType == NPCID_CYCLONE_POWER || npcType == NPCID_SHELL_POWER || npcType == NPCID_TINY_POWER
    );
    if(!isTransformPowerup) return;

    // Put old custom item in HeldBonus and clear custom powerup state cleanly
    int oldItem = s_customPowerupItemId[slot];
    s_customPowerup[slot].clear();
    s_customPowerupTexId[slot] = 0;
    s_customPowerupIniId[slot] = 0;
    s_customPowerupItemId[slot] = 0;
    s_hideSprite[slot] = false;
    if(oldItem > 0)
        Player[plrIdx].HeldBonus = NPCID(oldItem);
}


void onSaveGame(const std::string& worldFilePath, int saveSlot)
{
    for(int c = 1; c <= 5; ++c)
    {
        s_charState[c] = (int)SavedChar[c].State;
        s_charHeldBonus[c] = (int)SavedChar[c].HeldBonus;
        if(SavedChar[c].State <= 1)
        {
            s_charCustomPowerup[c].clear();
            s_charCustomItemId[c] = 0;
        }
    }
    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        int ch = (int)Player[i].Character;
        if(ch >= 1 && ch <= 5)
        {
            if(Player[i].Dead || (Player[i].State <= 1 && s_sessionPowerup[i].empty())) { s_charCustomPowerup[ch].clear(); s_charCustomItemId[ch] = 0; }
            else { s_charCustomPowerup[ch] = s_sessionPowerup[i]; s_charCustomItemId[ch] = s_sessionItemId[i]; }
            s_charState[ch] = Player[i].Dead ? 1 : (int)Player[i].State;
            s_charHeldBonus[ch] = (int)Player[i].HeldBonus;
        }
    }
    writeCpFile(worldFilePath, saveSlot);
}

void onLoadGame(const std::string& worldFilePath, int saveSlot)
{
    for(int c = 1; c <= 5; ++c) { s_charCustomPowerup[c].clear(); s_charCustomItemId[c] = 0; s_charState[c] = (int)SavedChar[c].State; s_charHeldBonus[c] = (int)SavedChar[c].HeldBonus; }
    for(int i = 0; i < MAX_PLR_SLOTS; ++i) { s_sessionPowerup[i].clear(); s_sessionItemId[i] = 0; }
    s_entryDone = false; s_inLevelRestart = false;
    s_smb3Inventory.clear(); s_worldInvOpen = false; s_worldInvCursor = 0; s_worldInvScroll = 0; s_pendingStarman = false; s_worldCloudActive = false; s_pendingWorldHammer = false; s_pendingHammerInvIdx = -1; s_pendingAnchorLevelPath.clear();

    std::string path = getCpSavePathForWorld(worldFilePath, saveSlot);
    if(path.empty()) return;

    std::string txt;
    FILE* fp = Files::utf8_fopen(path.c_str(), "rb");
    if(fp)
    {
        char buf[1024];
        size_t n = 0;
        while((n = std::fread(buf, 1, sizeof(buf), fp)) > 0)
            txt.append(buf, n);
        std::fclose(fp);
    }
    else
    {
        Files::Data d = Files::load_file(path);
        if(!d.empty()) txt.assign(d.c_str(), d.size());
    }
    if(txt.empty()) return;

    std::vector<std::string> lines;
    size_t pos = 0;
    while(pos <= txt.size())
    {
        size_t eol = txt.find('\n', pos);
        if(eol == std::string::npos) { lines.push_back(txt.substr(pos)); break; }
        std::string line = txt.substr(pos, eol - pos);
        if(!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
        pos = eol + 1;
    }

    int stride = (lines.size() >= 20) ? 4 : 2;
    for(int c = 1; c <= 5; ++c)
    {
        size_t idx = (size_t)((c - 1) * stride);
        if(idx + 1 >= lines.size()) break;
        if(!lines[idx].empty())
        {
            s_charCustomPowerup[c] = lines[idx];
            s_charCustomItemId[c] = std::atoi(lines[idx + 1].c_str());
            if(SavedChar[c].State <= 1)
                SavedChar[c].State = 2;
        }
        if(stride == 4 && idx + 3 < lines.size())
        {
            int st = std::atoi(lines[idx + 2].c_str());
            int hb = std::atoi(lines[idx + 3].c_str());
            if(st >= 1 && st <= numStates && st > (int)SavedChar[c].State)
                SavedChar[c].State = (uint8_t)st;
            if(hb >= 0 && hb <= maxNPCType)
                SavedChar[c].HeldBonus = (uint16_t)hb;
            s_charState[c] = (int)SavedChar[c].State;
            s_charHeldBonus[c] = (int)SavedChar[c].HeldBonus;
        }
    }
    for(size_t li = 20; li < lines.size(); ++li)
    {
        if(lines[li].rfind("INV:", 0) == 0)
        {
            std::string rest = lines[li].substr(4);
            size_t sp = 0;
            while(sp < rest.size())
            {
                size_t cm = rest.find(',', sp);
                std::string tok = (cm == std::string::npos) ? rest.substr(sp) : rest.substr(sp, cm - sp);
                int nid = std::atoi(tok.c_str());
                if(nid >= 1 && nid <= maxNPCType && s_smb3Inventory.size() < 48)
                    s_smb3Inventory.push_back(nid);
                if(cm == std::string::npos) break;
                sp = cm + 1;
            }
        }
        else if(lines[li] == "CLOUD:1")
        {
            s_worldCloudActive = true;
        }
    }

    for(int i = 1; i <= numPlayers && i < MAX_PLR_SLOTS; ++i)
    {
        int ch = (int)Player[i].Character;
        if(ch >= 1 && ch <= 5)
        {
            Player[i] = SavedChar[ch];
            s_sessionPowerup[i] = s_charCustomPowerup[ch];
            s_sessionItemId[i] = s_charCustomItemId[ch];
            s_lastWatchState[i] = (int)Player[i].State;
            s_lastWatchHeld[i] = (int)Player[i].HeldBonus;
            s_lastWatchCp[i] = s_sessionPowerup[i];

            if(s_L && !s_sessionPowerup[i].empty())
            {
                lua_getglobal(s_L, "_XTechRestorePowerup");
                if(lua_isfunction(s_L, -1))
                {
                    lua_pushstring(s_L, s_sessionPowerup[i].c_str());
                    lua_pushinteger(s_L, i);
                    lua_pushinteger(s_L, s_sessionItemId[i]);
                    if(lua_pcall(s_L, 3, 0, 0) != 0)
                        reportError(s_L, "restoreLoadCP");
                }
                else lua_pop(s_L, 1);
            }
        }
    }
}

void onClearGame()
{
    for(int c = 1; c <= 5; ++c) { s_charCustomPowerup[c].clear(); s_charCustomItemId[c] = 0; s_charState[c] = 1; s_charHeldBonus[c] = 0; }
    s_entryDone = false; s_inLevelRestart = false;
    s_smb3Inventory.clear(); s_worldInvOpen = false; s_worldInvCursor = 0; s_worldInvScroll = 0; s_pendingStarman = false; s_worldCloudActive = false; s_pendingWorldHammer = false; s_pendingHammerInvIdx = -1; s_pendingAnchorLevelPath.clear();
    for(int i = 0; i < MAX_PLR_SLOTS; ++i)
    {
        s_sessionPowerup[i].clear();
        s_sessionItemId[i] = 0;
        s_customPowerup[i].clear();
        s_customPowerupTexId[i] = 0;
        s_customPowerupIniId[i] = 0;
        s_customPowerupItemId[i] = 0;
        s_hideSprite[i] = false;
        s_lastWatchState[i] = 0;
        s_lastWatchHeld[i] = 0;
        s_lastWatchCp[i].clear();
    }
}

static StdPicture* getOrLoadNpcIcon(int npcId)
{
    if(npcId <= 0 || npcId > maxNPCType) return nullptr;
    if(GFXNPCBMP[npcId].inited) return &GFXNPCBMP[npcId];
    static std::unordered_map<int, std::unique_ptr<StdPicture>> s_worldNpcIcons;
    auto it = s_worldNpcIcons.find(npcId);
    if(it != s_worldNpcIcons.end())
        return it->second->inited ? it->second.get() : nullptr;
    std::string p = resolveFileAny(fmt::sprintf_ne("npc-%d.png", npcId), true);
    if(p.empty()) p = resolveFileAny(fmt::sprintf_ne("powerups/npc-%d.png", npcId), true);
    if(p.empty()) p = resolveFileAny(fmt::sprintf_ne("graphics/npc/npc-%d.png", npcId), true);
    if(p.empty()) p = resolveFileAny(fmt::sprintf_ne("graphics/npc-%d.png", npcId), true);
    if(p.empty())
    {
        s_worldNpcIcons[npcId] = std::make_unique<StdPicture>();
        return nullptr;
    }
    auto pic = std::make_unique<StdPicture>();
    XRender::lazyLoadPicture(*pic, p);
    StdPicture* raw = pic.get();
    s_worldNpcIcons[npcId] = std::move(pic);
    return raw->inited ? raw : nullptr;
}

StdPicture* getNpcIconTex(int npcId)
{
    return getOrLoadNpcIcon(npcId);
}

bool drawWorldCustomPlayer(int drawX, int drawY, int wpW, int wpH)
{
    (void)drawX; (void)drawY; (void)wpW; (void)wpH;
    return false; // Revert to standard vanilla map player sprite!
    int texId = s_customPowerupTexId[1];
    if(texId < 1 || texId > (int)s_images.size()) return false;
    StdPicture& pic = *s_images[texId - 1];
    if(!pic.inited || pic.w < 100 || pic.h < 100) return false;

    int wf = (int)WorldPlayer[1].Frame;
    int step = wf & 1;
    int col = 5, row = step;
    int dir = wf / 2; // 0=down, 1=left, 2=up, 3=right
    if(dir == 0)      { col = 4; row = 9; }           // front-facing frame 0
    else if(dir == 1) { col = 4; row = 8 - step; }    // left walking 1..2
    else if(dir == 2) { col = 7; row = 4 + step; }    // up climbing 25..26
    else              { col = 5; row = step; }        // right walking 1..2

    int sx = col * 100 + 26;
    int sy = row * 100 + 18;
    int sw = 48;
    int sh = 64;

    int iniId = s_customPowerupIniId[1];
    if(iniId >= 1 && iniId <= (int)s_playerCalibs.size())
    {
        const auto& cal = s_playerCalibs[iniId - 1];
        auto it = cal.frames.find(col * 10 + row);
        if(it != cal.frames.end() && it->second.valid)
        {
            int cw = (cal.width > 0) ? cal.width : 24;
            int ch = (cal.height > 0) ? cal.height : 54;
            sx = col * 100 + std::max(0, it->second.offX - 8);
            sy = row * 100 + std::max(0, it->second.offY - 6);
            sw = std::min(100 - (sx - col * 100), cw + 16);
            sh = std::min(100 - (sy - row * 100), ch + 10);
        }
    }

    int dstW = 30;
    int dstH = 40;
    int dx = drawX + (wpW - dstW) / 2;
    int dy = drawY + wpH - dstH - (step * 2);
    XRender::renderTextureScaleEx(dx, dy, dstW, dstH, pic, sx, sy, sw, sh, 0, nullptr, X_FLIP_NONE, XTColor(255, 255, 255, 255));
    return true;
}

void drawWorldCustomHud(int screenLeft, int screenTop, int screenW)
{
    if(numPlayers < 1) return;
    int held = (int)Player[1].HeldBonus;
    int cpItem = s_customPowerupItemId[1];
    if(cpItem <= 0 && !s_sessionPowerup[1].empty())
        cpItem = s_sessionItemId[1];

    int x = screenLeft + screenW - 64;
    int y = screenTop + 8;

    // 1. Draw Inventory Box (HeldBonus) on World Map!
    if(held > 0)
    {
        if(GFX.Container[0].inited)
            XRender::renderTextureBasic(x, y, GFX.Container[0]);
        else
            XRender::renderRect(x, y, 52, 52, XTColor(0, 0, 0, 180), true);
        if(StdPicture* icon = getOrLoadNpcIcon(held))
        {
            int w = (NPCWidthGFX(held) > 0) ? NPCWidthGFX(held) : NPCWidth(held);
            int h = (NPCHeightGFX(held) > 0) ? NPCHeightGFX(held) : NPCHeight(held);
            if(w <= 0 || w > 48) w = std::min(32, icon->w);
            if(h <= 0 || h > 48) h = std::min(32, icon->h);
            XRender::renderTextureBasic(x + 26 - w / 2, y + 26 - h / 2, w, h, *icon, 0, 0);
        }
        x -= 60;
    }

    // 2. Draw Active Custom Powerup Badge on World Map!
    if(!s_customPowerup[1].empty() && cpItem > 0)
    {
        XRender::renderRect(x, y, 44, 44, XTColor(20, 20, 40, 190), true);
        XRender::renderRect(x, y, 44, 44, XTColor(255, 215, 0, 230), false);
        if(StdPicture* icon = getOrLoadNpcIcon(cpItem))
        {
            int w = (NPCWidthGFX(cpItem) > 0) ? NPCWidthGFX(cpItem) : NPCWidth(cpItem);
            int h = (NPCHeightGFX(cpItem) > 0) ? NPCHeightGFX(cpItem) : NPCHeight(cpItem);
            if(w <= 0 || w > 38) w = std::min(32, icon->w);
            if(h <= 0 || h > 38) h = std::min(32, icon->h);
            XRender::renderTextureBasic(x + 22 - w / 2, y + 22 - h / 2, w, h, *icon, 0, 0);
        }
    }
}

static void playWorldInvSfx(const char* name, int fallbackSfx)
{
    int cid = loadCustomSfx(name);
    if(cid >= 1 && cid <= (int)s_customSfx.size() && s_customSfx[cid - 1].chunk)
    {
        int ch = Mix_PlayChannel(-1, s_customSfx[cid - 1].chunk, 0);
        if(ch >= 0) Mix_Volume(ch, 128);
    }
    else if(fallbackSfx > 0)
    {
        PlaySound(fallbackSfx);
    }
}

static void equipSmb3InventoryItem(int idx)
{
    if(idx < 0 || idx >= (int)s_smb3Inventory.size() || numPlayers < 1) return;
    int npcId = s_smb3Inventory[idx];

    // SMB3 Map Cloud (959): toggle floating cloud on World Map to skip 1 locked level
    if(npcId == 959)
    {
        if(s_worldCloudActive)
        {
            PlaySound(SFX_BlockHit);
            return;
        }
        s_smb3Inventory.erase(s_smb3Inventory.begin() + idx);
        if(s_worldInvCursor >= (int)s_smb3Inventory.size() && s_worldInvCursor > 0) s_worldInvCursor--;
        if(s_worldInvScroll > s_worldInvCursor) s_worldInvScroll = s_worldInvCursor;
        s_worldCloudActive = true;
        s_worldInvOpen = false;
        PlaySound(SFX_Transform);
        saveCustomPowerupsToDisk();
        return;
    }

    // SMB3 Map Hammer (961): handled in world_loop against adjacent rocks/locked paths; kept if nothing nearby
    if(npcId == 961)
    {
        s_pendingWorldHammer = true;
        s_pendingHammerInvIdx = idx;
        s_worldInvOpen = false;
        return;
    }

    // SMB3 Map Anchor (960): warp directly into bonus Toad House level (anchor.lvlx / anchor.lvl)
    if(npcId == 960)
    {
        static const char* anchorNames[] = {"anchor.lvlx", "anchor.lvl", "toadhouse_anchor.lvlx", "toadhouse_anchor.lvl"};
        std::string foundPath;
        for(const char* fn : anchorNames)
        {
            if(!g_dirEpisode.getCurDir().empty())
                foundPath = g_dirEpisode.resolveFileCaseExistsAbs(fn);
            if(foundPath.empty())
                foundPath = resolveFileAny(fn, false);
            if(!foundPath.empty())
                break;
        }
        if(foundPath.empty())
        {
            PlaySound(SFX_BlockHit);
            s_statusMsg = "Put anchor.lvlx in episode folder!";
            s_statusTimer = 180;
            return;
        }
        s_smb3Inventory.erase(s_smb3Inventory.begin() + idx);
        if(s_worldInvCursor >= (int)s_smb3Inventory.size() && s_worldInvCursor > 0) s_worldInvCursor--;
        if(s_worldInvScroll > s_worldInvCursor) s_worldInvScroll = s_worldInvCursor;
        if(g_anchorAirshipType > 0 && g_anchorAirshipType <= maxLevelType && GFXLevelBMP[g_anchorAirshipType].inited)
        {
            s_anchorAnimActive = true;
            s_anchorTargetPath = foundPath;
            s_anchorAnimTick = 0;
            s_anchorShipX = numToD(WorldPlayer[1].Location.X) + 420.0;
            s_anchorShipY = numToD(WorldPlayer[1].Location.Y) - 72.0;
            PlaySound(SFX_Bullet);
        }
        else
        {
            s_pendingAnchorLevelPath = foundPath;
        }
        s_worldInvOpen = false;
        saveCustomPowerupsToDisk();
        return;
    }

    s_smb3Inventory.erase(s_smb3Inventory.begin() + idx);
    if(s_worldInvCursor >= (int)s_smb3Inventory.size() && s_worldInvCursor > 0)
        s_worldInvCursor--;
    if(s_worldInvScroll > s_worldInvCursor)
        s_worldInvScroll = s_worldInvCursor;

    int ch = (Player[1].Character >= 1 && Player[1].Character <= 5) ? (int)Player[1].Character : 1;

    int legacyState = 0;
    if(npcId == 9 || npcId == 184 || npcId == 185 || npcId == 249 || npcId == 250) legacyState = 2;
    else if(npcId == 14 || npcId == 182 || npcId == 183) legacyState = 3;
    else if(npcId == 34) legacyState = 4;
    else if(npcId == 169) legacyState = 5;
    else if(npcId == 170) legacyState = 6;
    else if(npcId == 264 || npcId == 277) legacyState = 7;

    if(legacyState > 0)
    {
        if(s_L)
        {
            lua_getglobal(s_L, "_XTechBuiltinMods");
            if(lua_istable(s_L, -1))
            {
                lua_getfield(s_L, -1, "customPowerups");
                if(lua_istable(s_L, -1))
                {
                    lua_getfield(s_L, -1, "setPowerup");
                    if(lua_isfunction(s_L, -1))
                    {
                        lua_pushstring(s_L, "");
                        pushPlayer(s_L, 1);
                        lua_pushboolean(s_L, 1);
                        if(lua_pcall(s_L, 3, 0, 0) != 0) reportError(s_L, "invClearCP");
                    }
                    else lua_pop(s_L, 1);
                }
                lua_pop(s_L, 1);
            }
            lua_pop(s_L, 1);
        }
        _xtech_clear_custom(1);
        Player[1].State = (uint8_t)legacyState;
        SavedChar[ch].State = (uint8_t)legacyState;
        s_charState[ch] = legacyState;
        s_lastWatchState[1] = legacyState;
        s_lastWatchCp[1].clear();
        PlaySound((legacyState >= 4 && legacyState <= 6) ? SFX_Transform : SFX_PlayerGrow);
        saveCustomPowerupsToDisk();
        return;
    }

    if(npcId == 90 || npcId == 186 || npcId == 187 || npcId == 273)
    {
        Lives = std::min(99, Lives + 1);
        PlaySound(SFX_1up);
        saveCustomPowerupsToDisk();
        return;
    }

    if(npcId == 293)
    {
        if(Player[1].HeldBonus == 0)
        {
            Player[1].HeldBonus = NPCID(293);
            SavedChar[ch].HeldBonus = 293;
            s_charHeldBonus[ch] = 293;
            PlaySound(SFX_GotItem);
        }
        else
        {
            s_pendingStarman = true;
            PlaySound(SFX_Transform);
        }
        saveCustomPowerupsToDisk();
        return;
    }

    std::string cpName;
    int baseState = 2;
    bool isSmoke = false;
    if(s_L)
    {
        lua_getglobal(s_L, "_XTechBuiltinMods");
        if(lua_istable(s_L, -1))
        {
            lua_getfield(s_L, -1, "customPowerups");
            if(lua_istable(s_L, -1))
            {
                lua_getfield(s_L, -1, "_itemToPowerup");
                if(lua_istable(s_L, -1))
                {
                    lua_rawgeti(s_L, -1, npcId);
                    if(lua_isstring(s_L, -1))
                        cpName = lua_tostring(s_L, -1);
                    lua_pop(s_L, 1);
                }
                lua_pop(s_L, 1);

                if(!cpName.empty())
                {
                    lua_getfield(s_L, -1, "_powerups");
                    if(lua_istable(s_L, -1))
                    {
                        lua_getfield(s_L, -1, cpName.c_str());
                        if(lua_istable(s_L, -1))
                        {
                            lua_getfield(s_L, -1, "basePowerup");
                            if(lua_isnumber(s_L, -1)) baseState = (int)lua_tointeger(s_L, -1);
                            lua_pop(s_L, 1);
                            lua_getfield(s_L, -1, "forcedStateType");
                            if(lua_isnumber(s_L, -1) && (int)lua_tointeger(s_L, -1) == 2) isSmoke = true;
                            lua_pop(s_L, 1);
                        }
                        lua_pop(s_L, 1);
                    }
                    lua_pop(s_L, 1);

                    lua_getfield(s_L, -1, "setPowerup");
                    if(lua_isfunction(s_L, -1))
                    {
                        lua_pushstring(s_L, cpName.c_str());
                        pushPlayer(s_L, 1);
                        lua_pushboolean(s_L, 1);
                        if(lua_pcall(s_L, 3, 0, 0) != 0) reportError(s_L, "invSetCP");
                    }
                    else lua_pop(s_L, 1);
                }
            }
            lua_pop(s_L, 1);
        }
        lua_pop(s_L, 1);
    }

    if(!cpName.empty())
    {
        if(baseState < 1 || baseState > numStates) baseState = 2;
        Player[1].State = (uint8_t)baseState;
        SavedChar[ch].State = (uint8_t)baseState;
        s_sessionPowerup[1] = cpName;
        s_sessionItemId[1] = npcId;
        s_customPowerup[1] = cpName;
        s_customPowerupItemId[1] = npcId;
        s_charCustomPowerup[ch] = cpName;
        s_charCustomItemId[ch] = npcId;
        s_charState[ch] = baseState;
        s_lastWatchState[1] = baseState;
        s_lastWatchHeld[1] = (int)Player[1].HeldBonus;
        s_lastWatchCp[1] = cpName;
        PlaySound(isSmoke ? SFX_Transform : SFX_PlayerGrow);
        saveCustomPowerupsToDisk();
        return;
    }

    Player[1].HeldBonus = NPCID(npcId);
    SavedChar[ch].HeldBonus = (uint16_t)npcId;
    s_charHeldBonus[ch] = npcId;
    PlaySound(SFX_GotItem);
    saveCustomPowerupsToDisk();
}

bool isWorldInventoryOpen()
{
    return s_worldInvOpen;
}

void handleWorldInventoryInput()
{
    if(numPlayers < 1) return;
    bool curDrop = Player[1].Controls.Drop;
    bool curAltRun = Player[1].Controls.AltRun;
    bool curLeft = Player[1].Controls.Left;
    bool curRight = Player[1].Controls.Right;
    bool curJump = Player[1].Controls.Jump;
    bool curAltJump = Player[1].Controls.AltJump;
    bool curStart = Player[1].Controls.Start;

    bool wasOpen = s_worldInvOpen;
    if((curDrop && !s_worldInvPrevDrop) || (curAltRun && !s_worldInvPrevAltRun))
    {
        s_worldInvOpen = !s_worldInvOpen;
        playWorldInvSfx("item-panel.ogg", SFX_Pause);
    }
    else if(s_worldInvOpen)
    {
        if((curAltJump && !s_worldInvPrevAltJump) || (curStart && !s_worldInvPrevStart))
        {
            s_worldInvOpen = false;
            playWorldInvSfx("item-panel.ogg", SFX_Pause);
        }
        else if(curLeft && !s_worldInvPrevLeft)
        {
            if(s_worldInvCursor > 0)
            {
                s_worldInvCursor--;
                PlaySound(SFX_Slide);
            }
            if(s_worldInvCursor < s_worldInvScroll)
                s_worldInvScroll = s_worldInvCursor;
        }
        else if(curRight && !s_worldInvPrevRight)
        {
            if(s_worldInvCursor + 1 < (int)s_smb3Inventory.size())
            {
                s_worldInvCursor++;
                PlaySound(SFX_Slide);
            }
            if(s_worldInvCursor >= s_worldInvScroll + 12)
                s_worldInvScroll = s_worldInvCursor - 11;
        }
        else if(curJump && !s_worldInvPrevJump)
        {
            if(!s_smb3Inventory.empty() && s_worldInvCursor >= 0 && s_worldInvCursor < (int)s_smb3Inventory.size())
            {
                int prevCount = (int)s_smb3Inventory.size();
                equipSmb3InventoryItem(s_worldInvCursor);
                if((int)s_smb3Inventory.size() != prevCount)
                    s_worldInvOpen = false;
            }
        }
    }

    s_worldInvPrevDrop = curDrop;
    s_worldInvPrevAltRun = curAltRun;
    s_worldInvPrevLeft = curLeft;
    s_worldInvPrevRight = curRight;
    s_worldInvPrevJump = curJump;
    s_worldInvPrevAltJump = curAltJump;
    s_worldInvPrevStart = curStart;

    if(wasOpen || s_worldInvOpen)
        s_worldInvBlockEnter = true;

    if(s_worldInvOpen)
    {
        Player[1].Controls.Up = false;
        Player[1].Controls.Down = false;
        Player[1].Controls.Left = false;
        Player[1].Controls.Right = false;
        Player[1].Controls.Jump = false;
        Player[1].Controls.AltJump = false;
        Player[1].Controls.Start = false;
        Player[1].UnStart = false;
    }
    else if(s_worldInvBlockEnter)
    {
        Player[1].Controls.Jump = false;
        Player[1].Controls.AltJump = false;
        Player[1].Controls.Start = false;
        Player[1].UnStart = false;
        if(!curJump && !curAltJump && !curStart)
            s_worldInvBlockEnter = false;
    }
}

void drawWorldInventory(int screenLeft, int screenTop, int screenW)
{
    if(!s_worldInvOpen) return;
    if(!s_titleBoxTried)
    {
        s_titleBoxTried = true;
        std::string tp = resolveFileAny("title-box.png", true);
        if(tp.empty()) tp = resolveFileAny("graphics/title-box.png", true);
        if(tp.empty()) tp = resolveFileAny("powerups/title-box.png", true);
        if(!tp.empty())
        {
            s_titleBoxPic = std::make_unique<StdPicture>();
            XRender::lazyLoadPicture(*s_titleBoxPic, tp);
        }
    }

    int panelW = (s_titleBoxPic && s_titleBoxPic->inited && s_titleBoxPic->w > 0) ? s_titleBoxPic->w : 608;
    int panelH = (s_titleBoxPic && s_titleBoxPic->inited && s_titleBoxPic->h > 0) ? s_titleBoxPic->h : 56;
    int boxX = screenLeft + (screenW - panelW) / 2;
    int boxY = screenTop + 12;

    if(s_titleBoxPic && s_titleBoxPic->inited)
        XRender::renderTextureBasic(boxX, boxY, *s_titleBoxPic);
    else
    {
        XRender::renderRect(boxX, boxY, panelW, panelH, XTColor(16, 20, 48, 235), true);
        XRender::renderRect(boxX, boxY, panelW, panelH, XTColor(255, 215, 0, 255), false);
    }

    int total = (int)s_smb3Inventory.size();
    if(total == 0)
    {
        SuperPrint("EMPTY", 3, boxX + panelW / 2 - 42, boxY + panelH / 2 - 8, XTColor(240, 240, 255, 255));
        return;
    }

    if(s_worldInvCursor >= total) s_worldInvCursor = total - 1;
    if(s_worldInvCursor < 0) s_worldInvCursor = 0;

    const int visSlots = std::max(1, std::min(12, (panelW - 24) / 48));
    if(s_worldInvCursor < s_worldInvScroll) s_worldInvScroll = s_worldInvCursor;
    if(s_worldInvCursor >= s_worldInvScroll + visSlots) s_worldInvScroll = s_worldInvCursor - visSlots + 1;
    if(s_worldInvScroll < 0) s_worldInvScroll = 0;

    const int slotStep = 48;
    int startX = boxX + (panelW - visSlots * slotStep) / 2;

    if(s_worldInvScroll > 0)
        SuperPrint("<", 3, boxX + 6, boxY + panelH / 2 - 8, XTColor(255, 225, 80, 255));
    if(s_worldInvScroll + visSlots < total)
        SuperPrint(">", 3, boxX + panelW - 18, boxY + panelH / 2 - 8, XTColor(255, 225, 80, 255));

    for(int s = 0; s < visSlots && (s_worldInvScroll + s) < total; ++s)
    {
        int idx = s_worldInvScroll + s;
        int npcId = s_smb3Inventory[idx];
        int slotX = startX + s * slotStep;
        int slotY = boxY + (panelH - 32) / 2;

        if(StdPicture* icon = getOrLoadNpcIcon(npcId))
        {
            int sw = (NPCWidthGFX(npcId) > 0) ? NPCWidthGFX(npcId) : NPCWidth(npcId);
            int sh = (NPCHeightGFX(npcId) > 0) ? NPCHeightGFX(npcId) : NPCHeight(npcId);
            if(sw <= 0 || sw > icon->w) sw = std::min(32, icon->w);
            if(sh <= 0 || sh > icon->h) sh = std::min(32, icon->h);
            int dw = sw, dh = sh;
            if(dw > 36 || dh > 36)
            {
                double scF = std::min(36.0 / dw, 36.0 / dh);
                dw = std::max(1, (int)(dw * scF));
                dh = std::max(1, (int)(dh * scF));
            }
            int dx = slotX + (slotStep - dw) / 2;
            int dy = boxY + (panelH - dh) / 2;
            XRender::renderTextureScaleEx(dx, dy, dw, dh, *icon, 0, 0, sw, sh, 0, nullptr, X_FLIP_NONE, XTColor(255, 255, 255, 255));
        }
        else
        {
            SuperPrint(std::to_string(npcId), 3, slotX + 8, slotY + 8, XTColor(255, 255, 255, 255));
        }

        if(idx == s_worldInvCursor)
        {
            int cx = slotX + 3, cy = boxY + (panelH - 42) / 2, cw = 42, ch = 42;
            XTColor yc(255, 230, 60, 255);
            XRender::renderRect(cx, cy, cw, 2, yc, true);
            XRender::renderRect(cx, cy + ch - 2, cw, 2, yc, true);
            XRender::renderRect(cx, cy, 2, ch, yc, true);
            XRender::renderRect(cx + cw - 2, cy, 2, ch, yc, true);
        }
    }
}

void onLevelRestart()
{
    s_inLevelRestart = true;
}

void onEditorTestStart()
{
    for(int i = 0; i < MAX_PLR_SLOTS; ++i)
    {
        s_sessionPowerup[i].clear();
        s_sessionItemId[i] = 0;
        s_customPowerup[i].clear();
        s_customPowerupTexId[i] = 0;
        s_customPowerupIniId[i] = 0;
        s_customPowerupItemId[i] = 0;
        s_lastWatchCp[i].clear();
        s_hideSprite[i] = false;
    }
    s_entryDone = false;
    s_inLevelRestart = false;
}

void onEditorTestEnd()
{
    onEditorTestStart();
}

bool isWorldCloudActive()
{
    return s_worldCloudActive;
}

void consumeWorldCloud()
{
    if(s_worldCloudActive)
    {
        s_worldCloudActive = false;
        saveCustomPowerupsToDisk();
    }
}

bool takePendingWorldHammer()
{
    if(!s_pendingWorldHammer) return false;
    s_pendingWorldHammer = false;
    return true;
}

void finishWorldHammer(bool used)
{
    if(used && s_pendingHammerInvIdx >= 0 && s_pendingHammerInvIdx < (int)s_smb3Inventory.size() && s_smb3Inventory[s_pendingHammerInvIdx] == 961)
    {
        s_smb3Inventory.erase(s_smb3Inventory.begin() + s_pendingHammerInvIdx);
        if(s_worldInvCursor >= (int)s_smb3Inventory.size() && s_worldInvCursor > 0) s_worldInvCursor--;
        if(s_worldInvScroll > s_worldInvCursor) s_worldInvScroll = s_worldInvCursor;
        saveCustomPowerupsToDisk();
    }
    else if(!used)
    {
        PlaySound(SFX_BlockHit);
    }
    s_pendingHammerInvIdx = -1;
}

bool takePendingAnchorLevel(std::string& outPath)
{
    if(s_pendingAnchorLevelPath.empty()) return false;
    outPath = s_pendingAnchorLevelPath;
    s_pendingAnchorLevelPath.clear();
    return true;
}

void drawWorldCloud(int drawX, int drawY, int wpH)
{
    if(!s_worldCloudActive) return;
    if(!s_cloudTried)
    {
        s_cloudTried = true;
        std::string cp = resolveFileAny("smb3map/cloud.png", true);
        if(cp.empty()) cp = resolveFileAny("cloud.png", true);
        if(cp.empty()) cp = resolveFileAny("graphics/smb3map/cloud.png", true);
        if(!cp.empty())
        {
            s_cloudPic = std::make_unique<StdPicture>();
            XRender::lazyLoadPicture(*s_cloudPic, cp);
        }
    }
    int cx = drawX;
    int cy = drawY + wpH - 26;
    if(s_cloudPic && s_cloudPic->inited)
    {
        int fw = std::min(32, s_cloudPic->w);
        int fh = (s_cloudPic->h >= 64) ? 32 : s_cloudPic->h;
        int fy = (s_cloudPic->h >= 64 && ((CommonFrame / 12) & 1)) ? fh : 0;
        XRender::renderTextureBasic(cx, cy, fw, fh, *s_cloudPic, 0, fy);
    }
    else
    {
        XRender::renderRect(cx - 2, cy + 12, 36, 14, XTColor(245, 250, 255, 220), true);
    }
}

bool isAnchorAnimActive()
{
    return s_anchorAnimActive;
}

bool tickAnchorAnim(std::string& outPath)
{
    if(!s_anchorAnimActive) return false;
    s_anchorAnimTick++;
    double targetX = numToD(WorldPlayer[1].Location.X);
    double targetY = numToD(WorldPlayer[1].Location.Y) - 12.0;
    s_anchorShipX -= 6.5;
    if(s_anchorShipX < targetX) s_anchorShipX = targetX;
    s_anchorShipY += (targetY - s_anchorShipY) * 0.12;
    if((s_anchorAnimTick % 16) == 1)
        PlaySound(SFX_Slide);
    if(s_anchorShipX <= targetX + 1.0)
    {
        s_anchorAnimActive = false;
        outPath = s_anchorTargetPath;
        s_anchorTargetPath.clear();
        return !outPath.empty();
    }
    return false;
}

void drawAnchorAnim(int camX, int camY)
{
    if(!s_anchorAnimActive) return;
    int lt = g_anchorAirshipType;
    if(lt < 1 || lt > maxLevelType || !GFXLevelBMP[lt].inited) return;
    StdPicture& pic = GFXLevelBMP[lt];
    int w = pic.w;
    int h = GFXLevelBig[lt] ? pic.h : std::min(32, pic.h);
    int sy = (!GFXLevelBig[lt] && pic.h >= 64) ? (32 * LevelFrame[lt]) : 0;
    if(sy + h > pic.h) sy = 0;
    double bob = std::sin(s_anchorAnimTick * 0.22) * 3.0;
    int dx = camX + (int)(s_anchorShipX + 0.5);
    int dy = camY + (int)(s_anchorShipY + bob + 0.5);
    XRender::renderTextureBasic(dx, dy, w, h, pic, 0, sy);
}


void onNpcSwapped(int dstIdx, int srcIdx)
{
    if(dstIdx < 1 || srcIdx < 1 || dstIdx > maxNPCs || srcIdx > maxNPCs)
        return;
    if(dstIdx == srcIdx)
    {
        if(s_npcUid[dstIdx] != 0) s_uidToIdx.erase(s_npcUid[dstIdx]);
        s_npcUid[dstIdx] = 0;
        s_npcInited[dstIdx] = false;
        s_npcLastType[dstIdx] = 0;
        s_npcMemExtra[dstIdx].clear();
        s_npcFloatAi1.erase(dstIdx);
        s_npcFloatAi2.erase(dstIdx);
        s_npcChuckInit[dstIdx] = false;
        if(s_L) refFree(s_L, s_npcDataRef[dstIdx]);
        else s_npcDataRef[dstIdx] = XTECH_NOREF;
        return;
    }

    if(s_npcUid[dstIdx] != 0)
        s_uidToIdx.erase(s_npcUid[dstIdx]);

    s_npcUid[dstIdx] = s_npcUid[srcIdx];
    s_npcUid[srcIdx] = 0;
    if(s_npcUid[dstIdx] != 0)
        s_uidToIdx[s_npcUid[dstIdx]] = dstIdx;

    s_npcInited[dstIdx] = s_npcInited[srcIdx];
    s_npcInited[srcIdx] = false;

    s_npcLastType[dstIdx] = s_npcLastType[srcIdx];
    s_npcLastType[srcIdx] = 0;

    s_npcMemExtra[dstIdx] = std::move(s_npcMemExtra[srcIdx]);
    s_npcMemExtra[srcIdx].clear();
    { auto f1 = s_npcFloatAi1.find(srcIdx); if(f1 != s_npcFloatAi1.end()) { s_npcFloatAi1[dstIdx] = f1->second; s_npcFloatAi1.erase(f1); } else s_npcFloatAi1.erase(dstIdx); }
    { auto f2 = s_npcFloatAi2.find(srcIdx); if(f2 != s_npcFloatAi2.end()) { s_npcFloatAi2[dstIdx] = f2->second; s_npcFloatAi2.erase(f2); } else s_npcFloatAi2.erase(dstIdx); }
    s_npcChuckInit[dstIdx] = s_npcChuckInit[srcIdx];
    s_npcChuckInit[srcIdx] = false;

    if(s_L)
        refFree(s_L, s_npcDataRef[dstIdx]);
    else
        s_npcDataRef[dstIdx] = XTECH_NOREF;
    s_npcDataRef[dstIdx] = s_npcDataRef[srcIdx];
    s_npcDataRef[srcIdx] = XTECH_NOREF;
}

} // namespace LuaEngine
