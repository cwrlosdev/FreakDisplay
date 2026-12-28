#pragma once
// Config.h -- persisted at ~/.config/freakdisplay/client.cfg

#include <string>
#include <fstream>
#include <cstdlib>
#include <cstdint>

namespace FreakDisplay
{
    struct ClientConfig
    {
        std::string hostIp;      // empty = auto-discover on the LAN
        uint16_t port = 7624;
        bool autoConnect = true; // connect on launch (auto or to the last known IP)
        bool audioPlayback = true;
        uint32_t preferredWidth = 0;  // 0 = accept whatever the Host offers
        uint32_t preferredHeight = 0;
        uint32_t preferredFps = 0;    // 0 = no preference

        static std::string DefaultPath()
        {
            const char* home = getenv("HOME");
            std::string dir = home ? std::string(home) + "/.config/freakdisplay" : "/tmp/freakdisplay";
            return dir + "/client.cfg";
        }
        static std::string DefaultDir()
        {
            const char* home = getenv("HOME");
            return home ? std::string(home) + "/.config/freakdisplay" : "/tmp/freakdisplay";
        }

        bool Load(const std::string& path)
        {
            std::ifstream in(path);
            if (!in) return false;
            std::string line;
            while (std::getline(in, line))
            {
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string key = line.substr(0, eq), val = line.substr(eq + 1);
                if (key == "hostIp") hostIp = val;
                else if (key == "port") port = static_cast<uint16_t>(std::stoi(val));
                else if (key == "autoConnect") autoConnect = (val == "1");
                else if (key == "audioPlayback") audioPlayback = (val == "1");
                else if (key == "preferredWidth") preferredWidth = static_cast<uint32_t>(std::stoul(val));
                else if (key == "preferredHeight") preferredHeight = static_cast<uint32_t>(std::stoul(val));
                else if (key == "preferredFps") preferredFps = static_cast<uint32_t>(std::stoul(val));
            }
            return true;
        }

        bool Save(const std::string& path) const
        {
            std::ofstream out(path, std::ios::trunc);
            if (!out) return false;
            out << "hostIp=" << hostIp << "\n"
                << "port=" << port << "\n"
                << "autoConnect=" << (autoConnect ? 1 : 0) << "\n"
                << "audioPlayback=" << (audioPlayback ? 1 : 0) << "\n"
                << "preferredWidth=" << preferredWidth << "\n"
                << "preferredHeight=" << preferredHeight << "\n"
                << "preferredFps=" << preferredFps << "\n";
            return true;
        }
    };
}
