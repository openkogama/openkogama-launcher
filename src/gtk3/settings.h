#pragma once

#include <string>
#include <vector>

struct GameServer {
    std::string name;
    std::string address;
    std::string title;
    std::string thumbnail; // raw PNG bytes
    std::vector<std::string> clients;

    bool accepts(const std::string &version) const;
    static std::string addressOf(const std::string &text);
};

namespace Settings {

std::vector<GameServer> servers();
void setServers(const std::vector<GameServer> &servers);

std::string publicList();
void setPublicList(const std::string &url);

bool publicView();
void setPublicView(bool on);

std::string currentServer();
void setCurrentServer(const std::string &address);

bool rulesSeen(const std::string &address, const std::vector<std::string> &rules);
void setRulesSeen(const std::string &address, const std::vector<std::string> &rules);

std::string lastInstance();
void setLastInstance(const std::string &path);

std::string nickname();
void setNickname(const std::string &name);

std::string accountsUrl();
std::string accountsSite();
std::string eventUrl();

std::string accountVerifier();
void setAccountVerifier(const std::string &verifier);

std::string accountName();
std::string accountToken();
void setAccount(const std::string &name, const std::string &token);
void forgetAccount();

std::string rendezvous();

std::string publicSecret();
std::string newPublicSecret();

int hostWorld();
void setHostWorld(int world);

bool consoleOnLaunch();
void setConsoleOnLaunch(bool on);

bool consoleOnCrash();
void setConsoleOnCrash(bool on);

bool discordPresence();
void setDiscordPresence(bool on);

bool clientPatch(const std::string &id);
void setClientPatch(const std::string &id, bool on);

std::string language();
void setLanguage(const std::string &code);

std::string style();
void setStyle(const std::string &style);

std::string theme();
void setTheme(const std::string &theme);

bool askMapClientVersion();
void setAskMapClientVersion(bool on);

std::string protonPath();
void setProtonPath(const std::string &path);

std::string worldPublishedDate(int worldId);
void setWorldPublishedDate(int worldId, const std::string &published);
void removeWorldPublishedDate(int worldId);
std::string lookupCachedArchiveMapDate(const std::string &worldName);

} // namespace Settings
