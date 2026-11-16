#pragma once

#include <string>

struct clipMap_t;
bool DB_T4OatRunNativeCollisionTests(std::string &error);
bool DB_T4OatInstallNativeCollision(std::string &error);
bool DB_T4OatNativeCollisionIsBound();
bool DB_T4OatOwnsNativeClipMap(const clipMap_t *clipMap);
bool DB_T4OatNativeCollisionThreadDataInitialized();
void DB_T4OatMarkNativeCollisionThreadDataInitialized();
void DB_T4OatNotifyNativeClipMapShutdown();
void DB_T4OatReleaseNativeCollision();
bool DB_T4OatVerifyLinkedWorld(std::string &error);
bool DB_T4OatSelectAndInstallIW3GameplaySpawn(std::string &error);
void DB_T4OatCheckCoopSpawnCollision();
