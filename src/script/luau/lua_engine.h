#pragma once
#ifndef THEXTECH_LUA_ENGINE_H
#define THEXTECH_LUA_ENGINE_H

#include <string>

struct Player_t;
struct XTColor;
struct StdPicture;

namespace LuaEngine
{
    void onLevelLoad();
    void onLevelRestart();
    void onEditorTestStart();
    void onEditorTestEnd();
    void onWorldLoad();
    void unload();
    void onTick();
    void onTickEnd();
    void onDraw();
    void onTickNPC(int npcIdx);
    bool hasCustomNpcScript(int id);
    void onDrawNPC(int npcIdx);
    bool onTouchNPC(int npcIdx, int plrIdx);
    bool onHarmNPC(int npcIdx, int reason, int culprit);
    bool onKillNPC(int npcIdx, int reason);
    void onNpcSwapped(int dstIdx, int srcIdx);
    bool onPlayerHurt(int plrIdx);
    void onPlayerKill(int plrIdx);
    bool hasCustomPowerup(int plrIdx, const char* name);
    bool hasAnyCustomPowerup(int plrIdx);
    bool getCustomPlayerHitbox(const struct Player_t& p, int& w, int& h, int& dh);
    bool canGrabSide();
    bool canGrabTop();
    bool canGrabShell();
    bool onCollectNPC(int npcIdx, int plrIdx);
    bool onBlockHit(int blkIdx, bool fromAbove, int plrIdx);
    void onPreDrawPlayer(Player_t& p, int Z);
    bool onPlayerLavaHarm(int plrIdx);
    bool isWeakLava();
    bool isBlockCustomInvisible(int blockIdx);
    bool onDrawPlayer(Player_t& p, int Z, int sX, int sY, XTColor color);
    StdPicture* getCustomPlayerTexture(Player_t& p);
    StdPicture* getNpcIconTex(int npcId);
    void adjustCustomPlayerOffset(Player_t& p, int& offX, int& offY);
    void onVanillaTouchBonusEnd(int plrIdx, int npcType);
    void onSaveGame(const std::string& worldFilePath, int saveSlot);
    void onLoadGame(const std::string& worldFilePath, int saveSlot);
    void onClearGame();
    bool drawWorldCustomPlayer(int drawX, int drawY, int wpW, int wpH);
    void drawWorldCustomHud(int screenLeft, int screenTop, int screenW);
    bool isWorldInventoryOpen();
    void handleWorldInventoryInput();
    void drawWorldInventory(int screenLeft, int screenTop, int screenW);
    bool isWorldCloudActive();
    void consumeWorldCloud();
    bool takePendingWorldHammer();
    void finishWorldHammer(bool used);
    bool takePendingAnchorLevel(std::string& outPath);
    void drawWorldCloud(int drawX, int drawY, int wpH);
    bool isAnchorAnimActive();
    bool tickAnchorAnim(std::string& outPath);
    void drawAnchorAnim(int camX, int camY);
}

#endif
