#pragma once

#include <nlohmann/json.hpp>

#include <functional>
#include <string>

namespace Account {

struct Reply {
    int status = 0;
    nlohmann::json body = nlohmann::json::object();

    bool ok() const { return status == 200; }
    std::string error() const;
};

// Subscribe to sign-in / sign-out / token invalidation events; returns listener ID.
int addChangedListener(std::function<void()> cb);
void removeChangedListener(int id);

std::string name();
std::string signInPage();
Reply finishSignIn(const std::string &code);
Reply ticket(const std::string &server);
void signOut();
std::string authHeader();
void expired();

} // namespace Account
