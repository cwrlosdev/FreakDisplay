#pragma once
// Config.h
//
// Deliberately NOT a JSON/INI library dependency -- the config surface is
// tiny (a handful of scalars), so a plain "key=value per line" text file
// keeps the Host app's dependency list short (matches the stated
// preference for avoiding extra native dependencies where reasonable).

#include <string>
#include <fstream>
#include <sstream>
#include <cstdint>

namespace FreakDisplay
{
    struct HostConfig
    {
        uint16_t listenPort = 7624;
        uint32_t encodeWidth = 0;   // 0 = native (don't scale)
        uint32_t encodeHeight = 0;  // 0 = native
        uint32_t encodeFps = 60;
        bool audioEnabled = false;
        bool autoStartOnLaunch = false;

        static std::string DefaultPath()
        {
            char* appData = nullptr;
            size_t len = 0;
            std::string path = "FreakDisplay.cfg";
            if (_dupenv_s(&appData, &len, "APPDATA") == 0 && appData)
            {
                path = std::string(appData) + "\\FreakDisplay\\host.cfg";
                free(appData);
            }
            return path;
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
                std::string key = line.substr(0, eq);
                std::string val = line.substr(eq + 1);
                if (key == "listenPort") listenPort = static_cast<uint16_t>(std::stoi(val));
                else if (key == "encodeWidth") encodeWidth = static_cast<uint32_t>(std::stoul(val));
                else if (key == "encodeHeight") encodeHeight = static_cast<uint32_t>(std::stoul(val));
                else if (key == "encodeFps") encodeFps = static_cast<uint32_t>(std::stoul(val));
                else if (key == "audioEnabled") audioEnabled = (val == "1");
                else if (key == "autoStartOnLaunch") autoStartOnLaunch = (val == "1");
            }
            return true;
        }

        bool Save(const std::string& path) const
        {
            std::ofstream out(path, std::ios::trunc);
            if (!out) return false;
            out << "listenPort=" << listenPort << "\n"
                << "encodeWidth=" << encodeWidth << "\n"
                << "encodeHeight=" << encodeHeight << "\n"
                << "encodeFps=" << encodeFps << "\n"
                << "audioEnabled=" << (audioEnabled ? 1 : 0) << "\n"
                << "autoStartOnLaunch=" << (autoStartOnLaunch ? 1 : 0) << "\n";
            return true;
        }
    };
}
