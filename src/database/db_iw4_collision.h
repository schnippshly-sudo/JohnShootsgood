#pragma once

#include <string>

struct clipMap_t;

bool DB_IW4OatInstallNativeCollision(std::string &error);
void DB_IW4OatNotifyNativeClipMapShutdown();
void DB_IW4OatReleaseNativeCollision();
bool DB_IW4OatNativeCollisionThreadDataInitialized();
void DB_IW4OatMarkNativeCollisionThreadDataInitialized();
int DB_IW4OatCampaignTriggerClipHandle(unsigned int index);
