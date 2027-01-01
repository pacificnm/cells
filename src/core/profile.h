// The person's own file: who they are, and how they like Cells to look. One small SQLite file in their folder.
#pragma once
#include <map>
#include <string>

#include "form.h"

namespace cells {

struct Profile {
    std::string name, email;
    Picture avatar;
    bool empty() const { return name.empty() && email.empty() && !avatar; }
};
using Settings = std::map<std::string, std::string>;

// With no file there, both come back empty and it is still true.
bool readProfile(const std::string& path, Profile& who, Settings& settings, std::string* error);
// Makes the file if it isn't there. Without `who`, the profile stays as it is. Settings that aren't named stay too.
bool saveProfile(const std::string& path, const Profile* who, const Settings& settings, std::string* error);

}  // namespace cells
