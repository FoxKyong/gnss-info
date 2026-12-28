/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "casic.h"

#include <cstdio>

namespace model {

std::string nmea_sentence(std::string_view body) {
    unsigned char sum = 0;
    for (char c : body) {
        sum ^= static_cast<unsigned char>(c);
    }
    char tail[8];
    std::snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
    std::string sentence = "$";
    sentence.append(body);
    sentence += tail;
    return sentence;
}

std::string casic_enable_satellite_sentences() {
    // Fields: nGGA,nGLL,nGSA,nGSV,nRMC,nVTG,nZDA,nANT,nDHV,nLPS,res1,res2,
    //         nUTC,nGST,res3,res4,res5,nTIM
    return nmea_sentence("PCAS03,,,1,1,,,,,,,,,,,,,,");
}

}  // namespace model
