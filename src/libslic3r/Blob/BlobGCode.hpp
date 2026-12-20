#pragma once

// Blob Studio: keeps the printers' own G-code from driving the nozzle through the print.

#include <cstdio>
#include <cstdlib>
#include <string>

namespace Slic3r { namespace Blob {

// Raises every absolute G0-G3 move below `min_z` up to it. Printer profiles move at fixed low heights early in a print
// (the Bambu Lab A1's clog check crosses the plate at Z2 on the third layer), where a normal print is still thinner
// than that. Blob layers are thick, so the nozzle would hit the print.
inline std::string raise_low_moves(const std::string &gcode, double min_z)
{
    std::string out;
    out.reserve(gcode.size() + 16);
    bool relative = false;
    for (size_t begin = 0; begin < gcode.size();) {
        size_t end = gcode.find('\n', begin);
        end = end == std::string::npos ? gcode.size() : end + 1;
        const std::string line = gcode.substr(begin, end - begin);
        begin = end;

        size_t i = line.find_first_not_of(" \t");
        if (i == std::string::npos || (line[i] != 'G' && line[i] != 'g')) {
            out += line;
            continue;
        }
        char      *rest = nullptr;
        const long code = std::strtol(line.c_str() + i + 1, &rest, 10);
        const bool number_read = rest != line.c_str() + i + 1; // not a macro such as GET_POSITION
        i = size_t(rest - line.c_str());
        // G39.3 and the like are other commands than G39
        const bool plain = number_read && *rest != '.' && *rest != '_';
        if (plain && (code == 90 || code == 91))
            relative = code == 91;
        const size_t z = line.find_first_of("Zz;(\n", i);
        if (!plain || code < 0 || code > 3 || relative || z == std::string::npos || (line[z] != 'Z' && line[z] != 'z')) {
            out += line;
            continue;
        }
        char        *after = nullptr;
        const double value = std::strtod(line.c_str() + z + 1, &after);
        if (after == line.c_str() + z + 1 || value >= min_z) {
            out += line;
            continue;
        }
        char number[32];
        std::snprintf(number, sizeof(number), "%.3f", min_z);
        out.append(line, 0, z + 1).append(number).append(after);
    }
    return out;
}

}} // namespace Slic3r::Blob
