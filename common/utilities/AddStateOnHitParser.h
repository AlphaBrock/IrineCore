#pragma once

#include <cstddef>
#include <cstdlib>
#include <string>
#include <vector>

#include "StringUtil.h"

namespace IrineAddStateOnHit
{
    // Settings of state effect 178 (Holy Shield): add another state effect when hit.
    struct Info
    {
        float fRate;            // 0.0 - 1.0 chance per hit
        int nBlowIndex;         // state effect to add; 0 means none
        int nDurationTime;      // milliseconds
        int nMaxTriggerCount;   // 0 means no limit
        std::string strParam;   // value of the state effect to add

        Info() : fRate(0.0f), nBlowIndex(0), nDurationTime(0), nMaxTriggerCount(0) {}
    };

    // Accepts both table formats:
    //   "[rate;blowIndex;durationMs][param]"                        rate 1.0 = 100%
    //   "[a;b;c;d;percent;durationMs;maxTriggers;e][blowIndex/param]"  percent 100 = 100%
    // Fields a, b, c, d and e have no known meaning and are ignored.
    //
    // Returns false and leaves outInfo at its defaults if the value cannot be read or
    // the state effect is not inside 1 .. nBlowIndexEnd - 1.
    inline bool Parse(const char* szValue, int nBlowIndexEnd, Info& outInfo)
    {
        outInfo = Info();
        if (szValue == NULL)
            return false;

        std::vector<std::string> groups;
        TokenizeA(std::string(szValue), groups, "[]");
        if (groups.size() != 2)
            return false;

        std::vector<std::string> fields;
        TokenizeA(groups[0], fields, ";");

        Info info;
        if (fields.size() == 3)
        {
            info.fRate = static_cast<float>(atof(fields[0].c_str()));
            info.nBlowIndex = atoi(fields[1].c_str());
            info.nDurationTime = atoi(fields[2].c_str());
            info.strParam = groups[1];
        }
        else if (fields.size() == 8)
        {
            const std::string::size_type slash = groups[1].find('/');
            if (slash == std::string::npos)
                return false;

            info.fRate = static_cast<float>(atof(fields[4].c_str())) / 100.0f;
            info.nDurationTime = atoi(fields[5].c_str());
            info.nMaxTriggerCount = atoi(fields[6].c_str());
            info.nBlowIndex = atoi(groups[1].substr(0, slash).c_str());
            info.strParam = groups[1].substr(slash + 1);
        }
        else
            return false;

        if (info.nBlowIndex <= 0 || info.nBlowIndex >= nBlowIndexEnd)
            return false;

        outInfo = info;
        return true;
    }
}
