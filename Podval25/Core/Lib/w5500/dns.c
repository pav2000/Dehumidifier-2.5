//*****************************************************************************
//
//! \file dns.c
//! \brief DNS APIs Implement file.
//! \details Send DNS query & Receive DNS reponse.  \n
//!          It depends on stdlib.h & string.h in ansi-c library
//! \version 1.1.0
//! \date 2013/11/18
//! \par  Revision history
//!       <2013/10/21> 1st Release
//!       <2013/12/20> V1.1.0
//!         1. Remove secondary DNS server in DNS_run
//!            If 1st DNS_run failed, call DNS_run with 2nd DNS again
//!         2. DNS_timerHandler -> DNS_time_handler
//!         3. Remove the unused define
//!         4. Integrated dns.h dns.c & dns_parse.h dns_parse.c into dns.h & dns.c
//!       <2013/12/20> V1.1.0
//!
//! \author Eric Jung & MidnightCow
//! \copyright
//!
//! Copyright (c)  2013, WIZnet Co., LTD.
//! All rights reserved.
//!
//! Redistribution and use in source and binary forms, with or without
//! modification, are permitted provided that the following conditions
//! are met:
//!
//!     * Redistributions of source code must retain the above copyright
//! notice, this list of conditions and the following disclaimer.
//!     * Redistributions in binary form must reproduce the above copyright
//! notice, this list of conditions and the following disclaimer in the
//! documentation and/or other materials provided with the distribution.
//!     * Neither the name of the <ORGANIZATION> nor the names of its
//! contributors may be used to endorse or promote products derived
//! from this software without specific prior written permission.
//!
//! THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
//! AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
//! IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
//! ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
//! LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
//! CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
//! SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
//! INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
//! CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
//! ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
//! THE POSSIBILITY OF SUCH DAMAGE.
//
//*****************************************************************************

#include <stdbool.h>
#include <string.h>
#include "socket.h"
#include "dns.h"

#define DNS_HEADER_SIZE 12U

extern void _delay(int t);

static uint8_t *s_message;
static uint8_t s_socket;
static uint16_t s_id;
static volatile uint32_t s_seconds;

static uint16_t Read16(const uint8_t *p)
{
    return ((uint16_t)p[0] << 8) | p[1];
}

static uint32_t Read32(const uint8_t *p)
{
    return ((uint32_t)Read16(p) << 16) | Read16(p + 2);
}

static uint16_t BuildQuery(const char *name)
{
    memset(s_message, 0, DNS_HEADER_SIZE);
    s_message[0] = (uint8_t)(s_id >> 8);
    s_message[1] = (uint8_t)s_id;
    s_message[2] = 1; /* Recursion desired. */
    s_message[5] = 1; /* One question. */

    size_t used = DNS_HEADER_SIZE;
    while (*name)
    {
        const char *dot = strchr(name, '.');
        size_t length = dot ? (size_t)(dot - name) : strlen(name);
        if (!length || length > 63 || used + length + 6U > MAX_DNS_BUF_SIZE) { return 0; }
        s_message[used++] = (uint8_t)length;
        memcpy(s_message + used, name, length);
        used += length;
        if (!dot) { break; }
        name = dot + 1;
    }

    static const uint8_t questionEnd[] = {0, 0, 1, 0, 1}; /* Root, A, IN. */
    memcpy(s_message + used, questionEnd, sizeof(questionEnd));
    return (uint16_t)(used + sizeof(questionEnd));
}

/* Skip a wire-format name. A compression pointer terminates the name in
 * this record; its target need not be expanded to find the next field. */
static const uint8_t *SkipName(const uint8_t *p, const uint8_t *end)
{
    while (p < end)
    {
        uint8_t length = *p++;
        if (length == 0) { return p; }
        if ((length & 0xC0U) == 0xC0U) { return p < end ? p + 1 : NULL; }
        if (length > 63 || length > end - p) { return NULL; }
        p += length;
    }
    return NULL;
}

static bool ParseAnswer(int32_t length, uint8_t address[4], uint32_t *ttl)
{
    if (length < (int32_t)DNS_HEADER_SIZE || (s_message[2] & 0xFAU) != 0x80U ||
        (s_message[3] & 0x0FU) || Read16(s_message + 4) != 1)
    {
        return false;
    }
    const uint8_t *end = s_message + length;
    const uint8_t *p = SkipName(s_message + DNS_HEADER_SIZE, end);
    if (!p || end - p < 4 || Read16(p) != 1 || Read16(p + 2) != 1) { return false; }
    p += 4;

    bool found = false;
    uint32_t lifetime = UINT32_MAX;
    uint16_t answers = Read16(s_message + 6);
    for (uint16_t i = 0; i < answers; ++i)
    {
        p = SkipName(p, end);
        if (!p || end - p < 10) { return false; }
        uint16_t type = Read16(p), klass = Read16(p + 2), size = Read16(p + 8);
        uint32_t seconds = Read32(p + 4);
        p += 10;
        if (size > end - p) { return false; }
        if (klass == 1 && type == 5 && seconds < lifetime) { lifetime = seconds; }
        if (klass == 1 && type == 1 && size == 4 && !found)
        {
            memcpy(address, p, 4);
            found = true;
            if (seconds < lifetime) { lifetime = seconds; }
        }
        p += size;
    }
    if (found) { *ttl = lifetime; }
    return found;
}

void DNS_init(uint8_t socketId, uint8_t *buffer)
{
    s_socket = socketId;
    s_message = buffer;
    s_id = DNS_MSG_ID;
}

int8_t DNS_run(uint8_t *server, const char *name, uint8_t address[4], uint32_t *ttl)
{
    if (!name[0] || socket(s_socket, Sn_MR_UDP, 0, SF_IO_NONBLOCK) != s_socket) { return 0; }
    ++s_id;
    int8_t result = 0;
    for (unsigned attempt = 0; attempt <= MAX_DNS_RETRY; ++attempt)
    {
        /* A reply can overwrite the scratch buffer, even if it is ignored. */
        uint16_t queryLength = BuildQuery(name);
        if (!queryLength) { break; }
        if (sendto(s_socket, s_message, queryLength, server, IPPORT_DOMAIN) != queryLength)
        {
            continue;
        }

        uint32_t sent = s_seconds;
        while (s_seconds - sent < DNS_WAIT_TIME)
        {
            if (getSn_RX_RSR(s_socket) > 0)
            {
                uint8_t source[4] = {0};
                uint16_t port = 0;
                int32_t received = recvfrom(s_socket, s_message, MAX_DNS_BUF_SIZE, source, &port);
                if (received >= (int32_t)DNS_HEADER_SIZE && port == IPPORT_DOMAIN &&
                    !memcmp(source, server, 4) && Read16(s_message) == s_id)
                {
                    result = ParseAnswer(received, address, ttl);
                    close(s_socket);
                    return result;
                }
            }
            _delay(1);
        }
    }
    close(s_socket);
    return result;
}

void DNS_time_handler(void)
{
    ++s_seconds;
}
