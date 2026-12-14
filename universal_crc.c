/*
 * universal_crc - CRC code generator for C99 and Rust
 *
 * Copyright (C) 2011-2026 Danjel McGougan <danjel@mcgougan.se>
 *
 * Ideas and inspiration from at least these sources:
 *
 *   A PAINLESS GUIDE TO CRC ERROR DETECTION ALGORITHMS by Ross N. Williams
 *   (http://www.ross.net/crc/crcpaper.html)
 *
 *   PYCRC by Thomas Pircher
 *   (https://pycrc.org)
 *
 *   Everything we know about CRC but afraid to forget, by Andrew Kadatch and
 *   Bob Jenkins (2010): the interleaved algorithm is their interleaved
 *   word-by-word CRC, section 4.11
 *
 *   Fast CRC Computation for Generic Polynomials Using PCLMULQDQ
 *   Instruction, by Vinodh Gopal et al. (Intel, 2009): the clmul algorithm
 *
 * The built-in models come from the Catalogue of parametrised CRC
 * algorithms by Greg Cook (https://reveng.sourceforge.io/crc-catalogue/),
 * all those up to 64 bits.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * The code that this program generates is not covered by the GPL: it is
 * free to use, copy, modify and distribute for any purpose, without
 * conditions. See the notice in the generated code.
 */

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VERSION "2.2"
#define AUTHOR "Danjel McGougan"
#define CONTACT AUTHOR " <danjel@mcgougan.se>"

typedef uint64_t reg_t;

/*
 * CRC model, using the parameters of the Rocksoft model as in the CRC
 * catalogue. The polynomial and init are in normal (non-reflected) form.
 */
struct model {
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
};

struct catalogue_entry {
    const char *name;
    const char *aliases;    /* comma-separated */
    unsigned int width;
    reg_t poly;
    reg_t init;
    bool refin;
    bool refout;
    reg_t xorout;
    reg_t check;
    reg_t residue;
};

static const struct catalogue_entry catalogue[] = {
    { "CRC-3/GSM", "", 3, 0x3, 0x0, false, false, 0x7, 0x4, 0x2 },
    { "CRC-3/ROHC", "", 3, 0x3, 0x7, true, true, 0x0, 0x6, 0x0 },
    { "CRC-4/G-704", "CRC-4/ITU", 4, 0x3, 0x0, true, true, 0x0, 0x7, 0x0 },
    { "CRC-4/INTERLAKEN", "", 4, 0x3, 0xf, false, false, 0xf, 0xb, 0x2 },
    { "CRC-5/EPC-C1G2", "CRC-5/EPC", 5, 0x09, 0x09, false, false, 0x00, 0x00, 0x00 },
    { "CRC-5/G-704", "CRC-5/ITU", 5, 0x15, 0x00, true, true, 0x00, 0x07, 0x00 },
    { "CRC-5/USB", "", 5, 0x05, 0x1f, true, true, 0x1f, 0x19, 0x06 },
    { "CRC-6/CDMA2000-A", "", 6, 0x27, 0x3f, false, false, 0x00, 0x0d, 0x00 },
    { "CRC-6/CDMA2000-B", "", 6, 0x07, 0x3f, false, false, 0x00, 0x3b, 0x00 },
    { "CRC-6/DARC", "", 6, 0x19, 0x00, true, true, 0x00, 0x26, 0x00 },
    { "CRC-6/G-704", "CRC-6/ITU", 6, 0x03, 0x00, true, true, 0x00, 0x06, 0x00 },
    { "CRC-6/GSM", "", 6, 0x2f, 0x00, false, false, 0x3f, 0x13, 0x3a },
    { "CRC-7/MMC", "CRC-7", 7, 0x09, 0x00, false, false, 0x00, 0x75, 0x00 },
    { "CRC-7/ROHC", "", 7, 0x4f, 0x7f, true, true, 0x00, 0x53, 0x00 },
    { "CRC-7/UMTS", "", 7, 0x45, 0x00, false, false, 0x00, 0x61, 0x00 },
    { "CRC-8/AUTOSAR", "", 8, 0x2f, 0xff, false, false, 0xff, 0xdf, 0x42 },
    { "CRC-8/BLUETOOTH", "", 8, 0xa7, 0x00, true, true, 0x00, 0x26, 0x00 },
    { "CRC-8/CDMA2000", "", 8, 0x9b, 0xff, false, false, 0x00, 0xda, 0x00 },
    { "CRC-8/DARC", "", 8, 0x39, 0x00, true, true, 0x00, 0x15, 0x00 },
    { "CRC-8/DVB-S2", "", 8, 0xd5, 0x00, false, false, 0x00, 0xbc, 0x00 },
    { "CRC-8/GSM-A", "", 8, 0x1d, 0x00, false, false, 0x00, 0x37, 0x00 },
    { "CRC-8/GSM-B", "", 8, 0x49, 0x00, false, false, 0xff, 0x94, 0x53 },
    { "CRC-8/HITAG", "", 8, 0x1d, 0xff, false, false, 0x00, 0xb4, 0x00 },
    { "CRC-8/I-432-1", "CRC-8/ITU", 8, 0x07, 0x00, false, false, 0x55, 0xa1, 0xac },
    { "CRC-8/I-CODE", "", 8, 0x1d, 0xfd, false, false, 0x00, 0x7e, 0x00 },
    { "CRC-8/LTE", "", 8, 0x9b, 0x00, false, false, 0x00, 0xea, 0x00 },
    { "CRC-8/MAXIM-DOW", "CRC-8/MAXIM,DOW-CRC", 8, 0x31, 0x00, true, true, 0x00, 0xa1, 0x00 },
    { "CRC-8/MIFARE-MAD", "", 8, 0x1d, 0xc7, false, false, 0x00, 0x99, 0x00 },
    { "CRC-8/NRSC-5", "", 8, 0x31, 0xff, false, false, 0x00, 0xf7, 0x00 },
    { "CRC-8/OPENSAFETY", "", 8, 0x2f, 0x00, false, false, 0x00, 0x3e, 0x00 },
    { "CRC-8/ROHC", "", 8, 0x07, 0xff, true, true, 0x00, 0xd0, 0x00 },
    { "CRC-8/SAE-J1850", "", 8, 0x1d, 0xff, false, false, 0xff, 0x4b, 0xc4 },
    { "CRC-8/SMBUS", "CRC-8", 8, 0x07, 0x00, false, false, 0x00, 0xf4, 0x00 },
    { "CRC-8/TECH-3250", "CRC-8/AES,CRC-8/EBU", 8, 0x1d, 0xff, true, true, 0x00, 0x97, 0x00 },
    { "CRC-8/WCDMA", "", 8, 0x9b, 0x00, true, true, 0x00, 0x25, 0x00 },
    { "CRC-10/ATM", "CRC-10,CRC-10/I-610", 10, 0x233, 0x000, false, false, 0x000, 0x199, 0x000 },
    { "CRC-10/CDMA2000", "", 10, 0x3d9, 0x3ff, false, false, 0x000, 0x233, 0x000 },
    { "CRC-10/GSM", "", 10, 0x175, 0x000, false, false, 0x3ff, 0x12a, 0x0c6 },
    { "CRC-11/FLEXRAY", "CRC-11", 11, 0x385, 0x01a, false, false, 0x000, 0x5a3, 0x000 },
    { "CRC-11/UMTS", "", 11, 0x307, 0x000, false, false, 0x000, 0x061, 0x000 },
    { "CRC-12/CDMA2000", "", 12, 0xf13, 0xfff, false, false, 0x000, 0xd4d, 0x000 },
    { "CRC-12/DECT", "X-CRC-12", 12, 0x80f, 0x000, false, false, 0x000, 0xf5b, 0x000 },
    { "CRC-12/GSM", "", 12, 0xd31, 0x000, false, false, 0xfff, 0xb34, 0x178 },
    { "CRC-12/UMTS", "CRC-12/3GPP", 12, 0x80f, 0x000, false, true, 0x000, 0xdaf, 0x000 },
    { "CRC-13/BBC", "", 13, 0x1cf5, 0x0000, false, false, 0x0000, 0x04fa, 0x0000 },
    { "CRC-14/DARC", "", 14, 0x0805, 0x0000, true, true, 0x0000, 0x082d, 0x0000 },
    { "CRC-14/GSM", "", 14, 0x202d, 0x0000, false, false, 0x3fff, 0x30ae, 0x031e },
    { "CRC-15/CAN", "CRC-15", 15, 0x4599, 0x0000, false, false, 0x0000, 0x059e, 0x0000 },
    { "CRC-15/MPT1327", "", 15, 0x6815, 0x0000, false, false, 0x0001, 0x2566, 0x6815 },
    { "CRC-16/ARC", "ARC,CRC-16,CRC-16/LHA,CRC-IBM", 16, 0x8005, 0x0000, true, true, 0x0000, 0xbb3d, 0x0000 },
    { "CRC-16/CDMA2000", "", 16, 0xc867, 0xffff, false, false, 0x0000, 0x4c06, 0x0000 },
    { "CRC-16/CMS", "", 16, 0x8005, 0xffff, false, false, 0x0000, 0xaee7, 0x0000 },
    { "CRC-16/DDS-110", "", 16, 0x8005, 0x800d, false, false, 0x0000, 0x9ecf, 0x0000 },
    { "CRC-16/DECT-R", "R-CRC-16", 16, 0x0589, 0x0000, false, false, 0x0001, 0x007e, 0x0589 },
    { "CRC-16/DECT-X", "X-CRC-16", 16, 0x0589, 0x0000, false, false, 0x0000, 0x007f, 0x0000 },
    { "CRC-16/DNP", "", 16, 0x3d65, 0x0000, true, true, 0xffff, 0xea82, 0x66c5 },
    { "CRC-16/EN-13757", "", 16, 0x3d65, 0x0000, false, false, 0xffff, 0xc2b7, 0xa366 },
    { "CRC-16/GENIBUS", "CRC-16/DARC,CRC-16/EPC,CRC-16/EPC-C1G2,CRC-16/I-CODE", 16, 0x1021, 0xffff, false, false, 0xffff, 0xd64e, 0x1d0f },
    { "CRC-16/GSM", "", 16, 0x1021, 0x0000, false, false, 0xffff, 0xce3c, 0x1d0f },
    { "CRC-16/IBM-3740", "CRC-16/AUTOSAR,CRC-16/CCITT-false", 16, 0x1021, 0xffff, false, false, 0x0000, 0x29b1, 0x0000 },
    { "CRC-16/IBM-SDLC", "CRC-16/ISO-HDLC,CRC-16/ISO-IEC-14443-3-B,CRC-16/X-25,CRC-B,X-25", 16, 0x1021, 0xffff, true, true, 0xffff, 0x906e, 0xf0b8 },
    { "CRC-16/ISO-IEC-14443-3-A", "CRC-A", 16, 0x1021, 0xc6c6, true, true, 0x0000, 0xbf05, 0x0000 },
    { "CRC-16/KERMIT", "CRC-16/BLUETOOTH,CRC-16/CCITT,CRC-16/CCITT-true,CRC-16/V-41-LSB,CRC-CCITT,KERMIT", 16, 0x1021, 0x0000, true, true, 0x0000, 0x2189, 0x0000 },
    { "CRC-16/LJ1200", "", 16, 0x6f63, 0x0000, false, false, 0x0000, 0xbdf4, 0x0000 },
    { "CRC-16/M17", "", 16, 0x5935, 0xffff, false, false, 0x0000, 0x772b, 0x0000 },
    { "CRC-16/MAXIM-DOW", "CRC-16/MAXIM", 16, 0x8005, 0x0000, true, true, 0xffff, 0x44c2, 0xb001 },
    { "CRC-16/MCRF4XX", "", 16, 0x1021, 0xffff, true, true, 0x0000, 0x6f91, 0x0000 },
    { "CRC-16/MODBUS", "MODBUS", 16, 0x8005, 0xffff, true, true, 0x0000, 0x4b37, 0x0000 },
    { "CRC-16/NRSC-5", "", 16, 0x080b, 0xffff, true, true, 0x0000, 0xa066, 0x0000 },
    { "CRC-16/OPENSAFETY-A", "", 16, 0x5935, 0x0000, false, false, 0x0000, 0x5d38, 0x0000 },
    { "CRC-16/OPENSAFETY-B", "", 16, 0x755b, 0x0000, false, false, 0x0000, 0x20fe, 0x0000 },
    { "CRC-16/PROFIBUS", "CRC-16/IEC-61158-2", 16, 0x1dcf, 0xffff, false, false, 0xffff, 0xa819, 0xe394 },
    { "CRC-16/RIELLO", "", 16, 0x1021, 0xb2aa, true, true, 0x0000, 0x63d0, 0x0000 },
    { "CRC-16/SPI-FUJITSU", "CRC-16/AUG-CCITT", 16, 0x1021, 0x1d0f, false, false, 0x0000, 0xe5cc, 0x0000 },
    { "CRC-16/T10-DIF", "", 16, 0x8bb7, 0x0000, false, false, 0x0000, 0xd0db, 0x0000 },
    { "CRC-16/TELEDISK", "", 16, 0xa097, 0x0000, false, false, 0x0000, 0x0fb3, 0x0000 },
    { "CRC-16/TMS37157", "", 16, 0x1021, 0x89ec, true, true, 0x0000, 0x26b1, 0x0000 },
    { "CRC-16/UMTS", "CRC-16/BUYPASS,CRC-16/VERIFONE", 16, 0x8005, 0x0000, false, false, 0x0000, 0xfee8, 0x0000 },
    { "CRC-16/USB", "", 16, 0x8005, 0xffff, true, true, 0xffff, 0xb4c8, 0xb001 },
    { "CRC-16/XMODEM", "CRC-16/ACORN,CRC-16/LTE,CRC-16/V-41-MSB,XMODEM,ZMODEM", 16, 0x1021, 0x0000, false, false, 0x0000, 0x31c3, 0x0000 },
    { "CRC-17/CAN-FD", "", 17, 0x1685b, 0x00000, false, false, 0x00000, 0x04f03, 0x00000 },
    { "CRC-21/CAN-FD", "", 21, 0x102899, 0x000000, false, false, 0x000000, 0x0ed841, 0x000000 },
    { "CRC-24/BLE", "", 24, 0x00065b, 0x555555, true, true, 0x000000, 0xc25a56, 0x000000 },
    { "CRC-24/FLEXRAY-A", "", 24, 0x5d6dcb, 0xfedcba, false, false, 0x000000, 0x7979bd, 0x000000 },
    { "CRC-24/FLEXRAY-B", "", 24, 0x5d6dcb, 0xabcdef, false, false, 0x000000, 0x1f23b8, 0x000000 },
    { "CRC-24/INTERLAKEN", "", 24, 0x328b63, 0xffffff, false, false, 0xffffff, 0xb4f3e6, 0x144e63 },
    { "CRC-24/LTE-A", "", 24, 0x864cfb, 0x000000, false, false, 0x000000, 0xcde703, 0x000000 },
    { "CRC-24/LTE-B", "", 24, 0x800063, 0x000000, false, false, 0x000000, 0x23ef52, 0x000000 },
    { "CRC-24/OPENPGP", "CRC-24", 24, 0x864cfb, 0xb704ce, false, false, 0x000000, 0x21cf02, 0x000000 },
    { "CRC-24/OS-9", "", 24, 0x800063, 0xffffff, false, false, 0xffffff, 0x200fa5, 0x800fe3 },
    { "CRC-30/CDMA", "", 30, 0x2030b9c7, 0x3fffffff, false, false, 0x3fffffff, 0x04c34abf, 0x34efa55a },
    { "CRC-31/PHILIPS", "", 31, 0x04c11db7, 0x7fffffff, false, false, 0x7fffffff, 0x0ce9e46c, 0x4eaf26f1 },
    { "CRC-32/AIXM", "CRC-32Q", 32, 0x814141ab, 0x00000000, false, false, 0x00000000, 0x3010bf7f, 0x00000000 },
    { "CRC-32/AUTOSAR", "", 32, 0xf4acfb13, 0xffffffff, true, true, 0xffffffff, 0x1697d06a, 0x904cddbf },
    { "CRC-32/BASE91-D", "CRC-32D", 32, 0xa833982b, 0xffffffff, true, true, 0xffffffff, 0x87315576, 0x45270551 },
    { "CRC-32/BZIP2", "CRC-32/AAL5,CRC-32/DECT-B,B-CRC-32", 32, 0x04c11db7, 0xffffffff, false, false, 0xffffffff, 0xfc891918, 0xc704dd7b },
    { "CRC-32/CD-ROM-EDC", "", 32, 0x8001801b, 0x00000000, true, true, 0x00000000, 0x6ec2edc4, 0x00000000 },
    { "CRC-32/CKSUM", "CKSUM,CRC-32/POSIX", 32, 0x04c11db7, 0x00000000, false, false, 0xffffffff, 0x765e7680, 0xc704dd7b },
    { "CRC-32/ISCSI", "CRC-32/BASE91-C,CRC-32/CASTAGNOLI,CRC-32/INTERLAKEN,CRC-32C,CRC-32/NVME", 32, 0x1edc6f41, 0xffffffff, true, true, 0xffffffff, 0xe3069283, 0xb798b438 },
    { "CRC-32/ISO-HDLC", "CRC-32,CRC-32/ADCCP,CRC-32/V-42,CRC-32/XZ,PKZIP", 32, 0x04c11db7, 0xffffffff, true, true, 0xffffffff, 0xcbf43926, 0xdebb20e3 },
    { "CRC-32/JAMCRC", "JAMCRC", 32, 0x04c11db7, 0xffffffff, true, true, 0x00000000, 0x340bc6d9, 0x00000000 },
    { "CRC-32/MEF", "", 32, 0x741b8cd7, 0xffffffff, true, true, 0x00000000, 0xd2c22f51, 0x00000000 },
    { "CRC-32/MPEG-2", "", 32, 0x04c11db7, 0xffffffff, false, false, 0x00000000, 0x0376e6e7, 0x00000000 },
    { "CRC-32/XFER", "XFER", 32, 0x000000af, 0x00000000, false, false, 0x00000000, 0xbd0be338, 0x00000000 },
    { "CRC-40/GSM", "", 40, 0x0004820009, 0x0000000000, false, false, 0xffffffffff, 0xd4164fc646, 0xc4ff8071ff },
    { "CRC-64/ECMA-182", "CRC-64", 64, 0x42f0e1eba9ea3693, 0x0000000000000000, false, false, 0x0000000000000000, 0x6c40df5f0b497347, 0x0000000000000000 },
    { "CRC-64/GO-ISO", "", 64, 0x000000000000001b, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0xb90956c775a41001, 0x5300000000000000 },
    { "CRC-64/MS", "", 64, 0x259c84cba6426349, 0xffffffffffffffff, true, true, 0x0000000000000000, 0x75d4b74f024eceea, 0x0000000000000000 },
    { "CRC-64/NVME", "", 64, 0xad93d23594c93659, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0xae8b14860a799888, 0xf310303b2b6f6e42 },
    { "CRC-64/REDIS", "", 64, 0xad93d23594c935a9, 0x0000000000000000, true, true, 0x0000000000000000, 0xe9c6d914c4b8d9ca, 0x0000000000000000 },
    { "CRC-64/WE", "", 64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, false, false, 0xffffffffffffffff, 0x62ec59e3f1a4f00a, 0xfcacbebd5931a992 },
    { "CRC-64/XZ", "CRC-64/GO-ECMA", 64, 0x42f0e1eba9ea3693, 0xffffffffffffffff, true, true, 0xffffffffffffffff, 0x995dc9bbdf1939fa, 0x49958c9abd7d353f },
};

#define CATALOGUE_SIZE (sizeof(catalogue) / sizeof(catalogue[0]))

/*
 * Reference CRC implementation, slow but simple; used to generate tables
 * and test vectors
 */

static reg_t width_mask(unsigned int width)
{
    return width >= 64 ? ~(reg_t)0 : ((reg_t)1 << width) - 1;
}

static reg_t reflect(reg_t value, unsigned int bits)
{
    reg_t result = 0;
    unsigned int i;

    for (i = 0; i < bits; i++) {
        result = (result << 1) | (value & 1);
        value >>= 1;
    }
    return result;
}

/*
 * Feed the low nbits of value, most significant first, into a normal
 * register; bits above the 64 of value are zero
 */
static reg_t feed_bits(const struct model *m, reg_t reg, reg_t value, unsigned int nbits)
{
    reg_t top = (reg_t)1 << (m->width - 1);
    reg_t mask = width_mask(m->width);

    while (nbits > 0) {
        bool in = --nbits < 64 && ((value >> nbits) & 1);
        bool out = (reg & top) != 0;
        reg = (reg << 1) & mask;
        if (in != out) {
            reg ^= m->poly;
        }
    }
    return reg;
}

static reg_t crc_reference(const struct model *m, const uint8_t *data, size_t len)
{
    reg_t reg = m->init;
    size_t i;

    for (i = 0; i < len; i++) {
        reg = feed_bits(m, reg, m->refin ? reflect(data[i], 8) : data[i], 8);
    }
    if (m->refout) {
        reg = reflect(reg, m->width);
    }
    return reg ^ m->xorout;
}

static reg_t crc_check(const struct model *m)
{
    return crc_reference(m, (const uint8_t *)"123456789", 9);
}

/*
 * The residue as defined in the CRC catalogue: the register after reading
 * a codeword without errors, reflected if refout, without the final XOR
 */
static reg_t crc_residue(const struct model *m)
{
    reg_t reg = m->refout ? reflect(m->xorout, m->width) : m->xorout;

    reg = feed_bits(m, reg, 0, m->width);
    return m->refout ? reflect(reg, m->width) : reg;
}

static int compare_nocase(const char *a, const char *b, size_t n)
{
    for (; n > 0; a++, b++, n--) {
        int d = tolower((unsigned char)*a) - tolower((unsigned char)*b);
        if (d || !*a) {
            return d;
        }
    }
    return 0;
}

static const struct catalogue_entry *find_model(const char *name)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const char *a = catalogue[i].aliases;
        size_t len = strlen(name);

        if (strlen(catalogue[i].name) == len &&
            compare_nocase(catalogue[i].name, name, len) == 0) {
            return &catalogue[i];
        }
        while (*a) {
            const char *end = strchr(a, ',');
            size_t alen = end ? (size_t)(end - a) : strlen(a);
            if (alen == len && compare_nocase(a, name, len) == 0) {
                return &catalogue[i];
            }
            a += alen;
            if (*a == ',') {
                a++;
            }
        }
    }
    return NULL;
}

static const struct catalogue_entry *match_model(const struct model *m)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        if (e->width == m->width && e->poly == m->poly && e->init == m->init &&
            e->refin == m->refin && e->refout == m->refout && e->xorout == m->xorout) {
            return e;
        }
    }
    return NULL;
}

static struct model entry_model(const struct catalogue_entry *e)
{
    struct model m;

    m.width = e->width;
    m.poly = e->poly;
    m.init = e->init;
    m.refin = e->refin;
    m.refout = e->refout;
    m.xorout = e->xorout;
    return m;
}

/*
 * Code generation
 */

static void fail(const char *fmt, ...);

enum algo {
    ALGO_BITWISE,
    ALGO_NIBBLE,
    ALGO_NIBBLE2,
    ALGO_BYTE,
    ALGO_WORD,
    ALGO_INTERLEAVED,
    ALGO_CLMUL
};

static const struct {
    const char *name;
    enum algo algo;
    const char *description;
} algorithms[] = {
    { "bitwise", ALGO_BITWISE, "1 bit at a time, no table" },
    { "nibble", ALGO_NIBBLE, "4 bits at a time, 16-entry table" },
    { "nibble2", ALGO_NIBBLE2, "8 bits at a time, two lookups in a 32-entry table" },
    { "byte", ALGO_BYTE, "8 bits at a time, 256-entry table" },
    { "word", ALGO_WORD, "32 bits at a time, four lookups in a 1024-entry table" },
    { "interleaved", ALGO_INTERLEAVED,
      "64 bits at a time, several CRCs at once, 4096-entry table" },
    { "clmul", ALGO_CLMUL,
      "carry-less multiplication on x86-64 and ARM64, else interleaved" },
};

#define ALGORITHM_COUNT (sizeof(algorithms) / sizeof(algorithms[0]))

/* CRCs calculated at once by the interleaved algorithm, unless --interleave */
#define DEFAULT_INTERLEAVE 4

struct gen {
    struct model m;
    enum algo algo;
    const char *name;           /* prefix of identifiers and file names */
    char upper[64];             /* name in upper case, for macros */
    char table[64];             /* name of the table */
    const char *crc_type;       /* generated register type */
    const char *tab_type;       /* generated table entry type */
    bool custom_type;           /* crc_type is user-defined, may be wider */
    bool custom_table;          /* tab_type is user-defined, may be wider */
    unsigned int tbits;         /* bits in the natural CRC type: 8, 16, 32 or 64 */
    unsigned int shift;         /* tbits - width */
    bool narrow;                /* expressions need a cast back to crc_type */
    reg_t tmask;                /* mask of tbits bits */
    unsigned int interleave;    /* CRCs calculated at once by interleaved */
    bool test;
    bool rust;
    bool stdout_mode;           /* all files concatenated on stdout */
    const char *command;        /* canonical command line */
};

/*
 * How the generated code holds the CRC register
 *
 * The register is kept in the smallest of uint8_t, uint16_t, uint32_t and
 * uint64_t that has room for it: tbits bits. With refin, it is reflected,
 * kept in the low width bits and shifted right. Without refin, it is kept in
 * the top width bits (the low shift bits are zero) and shifted left. Either
 * way, the message bytes are XORed in at the end that is shifted out first,
 * and every table lookup is indexed by a whole byte or nibble.
 *
 * Type rules:
 * - Expressions on uint8_t and uint16_t are promoted to int, so they are cast
 *   back to the CRC type (narrow; cast()).
 * - A CRC type given with --crc-type may be wider than tbits bits, so left
 *   shifts are masked to tbits bits (custom_type; crc_shl()).
 * - A table type given with --table-type may be wider and unsigned, so left
 *   shifts of uint8_t and uint16_t registers are done in uint32_t to keep the
 *   whole expression unsigned (custom_table; crc_shl()).
 */

/* The code generator being run, for the placeholders */
static const struct gen *current;

/*
 * Returns a copy of fmt, to free, with these placeholders replaced:
 *   ${name}        prefix of the identifiers, such as crc
 *   ${NAME}        the prefix in upper case, for macros
 *   ${type}        generated register type
 *   ${table}       name of the table
 *   ${table_type}  table entry type for C
 */
static char *expand(const char *fmt)
{
    static const char *keys[] = { "${name}", "${NAME}", "${type}", "${table}", "${table_type}" };
    size_t size = strlen(fmt) + 1, len = 0;
    char *result = malloc(size);
    const char *p = fmt;

    while (result && *p) {
        const char *value = NULL;
        size_t skip = 1, vlen;

        if (p[0] == '$' && p[1] == '{') {
            const char *values[] = {
                current->name, current->upper, current->crc_type, current->table,
                current->tab_type
            };
            size_t k = 0;

            while (k < 5 && strncmp(p, keys[k], strlen(keys[k]))) {
                k++;
            }
            if (k == 5) {
                fail("internal error: unknown placeholder in \"%s\"", fmt);
            }
            value = values[k];
            skip = strlen(keys[k]);
        }
        vlen = value ? strlen(value) : 1;
        if (len + vlen + 1 > size) {
            size = 2 * (len + vlen + 1);
            result = realloc(result, size);
            if (!result) {
                break;
            }
        }
        memcpy(result + len, value ? value : p, vlen);
        len += vlen;
        p += skip;
    }
    if (!result) {
        fail("out of memory");
    }
    result[len] = 0;
    return result;
}

/*
 * Strings for building expressions. They are kept until free_strings(), so
 * they can be combined freely.
 */
struct string {
    struct string *next;
    char s[];
};

static struct string *strings;

/* vsprintf to a new string, with the placeholders of expand() */
static const char *vstr(const char *fmt, va_list ap)
{
    char *f = expand(fmt);
    struct string *s;
    va_list ap2;
    int len;

    va_copy(ap2, ap);
    len = vsnprintf(NULL, 0, f, ap2);
    va_end(ap2);
    s = len < 0 ? NULL : malloc(sizeof(*s) + (size_t)len + 1);
    if (!s) {
        fail("out of memory");
        free(f);
        return "";
    }
    vsnprintf(s->s, (size_t)len + 1, f, ap);
    free(f);
    s->next = strings;
    strings = s;
    return s->s;
}

/* sprintf to a new string, with the placeholders of expand() */
static const char *str(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    return s;
}

static void free_strings(void)
{
    while (strings) {
        struct string *next = strings->next;
        free(strings);
        strings = next;
    }
}

/*
 * Output of generated code, indented by the braces that are open: a line
 * that ends with { opens a block, and one that starts with } closes it.
 * Tabs at the start of a line add to the indentation, for continued lines.
 * Rust array literals also open blocks. C preprocessor lines and the inside
 * of extern "C" { } are not indented.
 */
static FILE *out;
static char *out_line;          /* the line being written */
static size_t out_len, out_size;
static unsigned int depth;      /* blocks open */
static bool extern_c;           /* inside extern "C" { } */

static void write_line(void)
{
    const char *text = out_line + strspn(out_line, "\t");
    unsigned int tabs = (unsigned int)(text - out_line);
    size_t len = strlen(text);
    unsigned int i;

    if (strstr(text, "${")) {
        fail("internal error: placeholder in an argument of emit(): %s", text);
    }
    if (text[0] == '}' || (current->rust && text[0] == ']')) {
        if (depth > 0) {
            depth--;
        } else if (extern_c) {
            extern_c = false;
        } else {
            fail("internal error: unbalanced } in the generated code");
        }
    }
    if (text[0] && (current->rust || text[0] != '#')) {
        for (i = 0; i < depth + tabs; i++) {
            fputs(current->rust ? "    " : "\t", out);
        }
    }
    fprintf(out, "%s\n", text);
    if (len > 0 && (text[len - 1] == '{' || (current->rust && text[len - 1] == '['))) {
        if (!strcmp(text, "extern \"C\" {")) {
            extern_c = true;
        } else {
            depth++;
        }
    }
    out_len = 0;
}

/* Writes generated code: printf with the placeholders of expand() */
static void emit(const char *fmt, ...)
{
    const char *s;
    va_list ap;

    va_start(ap, fmt);
    s = vstr(fmt, ap);
    va_end(ap);
    for (; *s; s++) {
        if (out_len + 1 >= out_size) {
            out_size = 2 * out_size + 256;
            out_line = realloc(out_line, out_size);
            if (!out_line) {
                fail("out of memory");
            }
        }
        if (*s == '\n') {
            out_line[out_len] = 0;
            write_line();
        } else {
            out_line[out_len++] = *s;
        }
    }
}

/* Checks that a generated file ended with all its lines and blocks closed */
static void check_output_complete(void)
{
    if (out_len || depth || extern_c) {
        fail("internal error: unbalanced braces in the generated code");
    }
}

static const char *hex(reg_t value, unsigned int digits)
{
    return str("0x%0*" PRIx64, (int)digits, value);
}

/* A register-sized constant */
static const char *rconst(const struct gen *g, reg_t value)
{
    return hex(value, g->tbits / 4);
}

/* expr cast back to the CRC type, if needed */
static const char *cast(const struct gen *g, const char *expr)
{
    return g->narrow ? str("(${type})(%s)", expr) : expr;
}

/* The register shifted left; see the type rules above */
static const char *crc_shl(const struct gen *g, unsigned int n)
{
    if (g->custom_type) {
        return str("((crc << %u) & %s)", n, rconst(g, g->tmask));
    }
    if (g->custom_table && g->tbits < 32) {
        return str("((uint32_t)crc << %u)", n);
    }
    return str("(crc << %u)", n);
}

/*
 * Byte k of a register held in var, which has bits bits, in the order the
 * register meets the message: byte 0 goes with the first message byte.
 * Masked unless it is the most significant byte.
 */
static const char *register_byte(const struct gen *g, const char *var, unsigned int bits,
                                 unsigned int k)
{
    unsigned int s = g->m.refin ? 8 * k : bits - 8 * (k + 1);
    bool top = s == bits - 8;

    if (s == 0) {
        return top ? var : str("%s & 0xff", var);
    }
    return top ? str("%s >> %u", var, s) : str("(%s >> %u) & 0xff", var, s);
}

/* Lookup in 256-entry sub-table part of the table */
static const char *lookup(unsigned int part, const char *index)
{
    return part ? str("${table}[0x%x + (%s)]", part * 0x100, index) : str("${table}[%s]", index);
}

/*
 * Table layout: parts sub-tables of 2^value_bits entries each. An entry is
 * the register after processing its index as value_bits message bits,
 * followed by part_zero_bits() zero bits.
 */
struct table_layout {
    unsigned int parts;
    unsigned int value_bits;
    unsigned int zero_bits;     /* zero bits per part */
    unsigned int skip_from;     /* parts from skip_from have skip_bits more */
    unsigned int skip_bits;
};

static struct table_layout table_layout(const struct gen *g)
{
    struct table_layout none = { 0, 0, 0, 0, 0 };
    struct table_layout nibble = { 1, 4, 0, 0, 0 };
    struct table_layout nibble2 = { 2, 4, 4, 0, 0 };
    struct table_layout byte = { 1, 8, 0, 0, 0 };
    struct table_layout word = { 4, 8, 8, 0, 0 };
    /*
     * Parts 0-7: a byte of a 64-bit word, followed by the rest of the word as
     * 0-7 zero bytes. Parts 8-15, unless the interleave level is 1: the same,
     * also followed by the other interleave - 1 words of the group.
     */
    struct table_layout interleaved = {
        g->interleave > 1 ? 16 : 8, 8, 8, 8, g->interleave > 1 ? 64 * (g->interleave - 2) : 0
    };

    switch (g->algo) {
    case ALGO_BITWISE: return none;
    case ALGO_NIBBLE: return nibble;
    case ALGO_NIBBLE2: return nibble2;
    case ALGO_BYTE: return byte;
    case ALGO_WORD: return word;
    case ALGO_INTERLEAVED: return interleaved;
    case ALGO_CLMUL: return interleaved;
    }
    return none;
}

static unsigned int part_zero_bits(struct table_layout l, unsigned int part)
{
    return part * l.zero_bits + (part >= l.skip_from ? l.skip_bits : 0);
}

static unsigned int table_size(const struct gen *g)
{
    struct table_layout l = table_layout(g);

    return l.parts << l.value_bits;
}

/*
 * Table entry: the register, in the generated code's layout, after
 * processing `bits` bits of value from a zero register, followed by
 * zero_bits zero bits
 */
static reg_t table_entry(const struct gen *g, unsigned int value, unsigned int bits,
                         unsigned int zero_bits)
{
    const struct model *m = &g->m;
    reg_t reg;

    if (m->refin) {
        reg = feed_bits(m, 0, reflect(value, bits), bits);
        reg = feed_bits(m, reg, 0, zero_bits);
        return reflect(reg, m->width);
    }
    reg = feed_bits(m, 0, value, bits);
    reg = feed_bits(m, reg, 0, zero_bits);
    return reg << g->shift;
}

/*
 * Values for an array initializer, as many on a line as fit in 80 columns
 * (a power of two). more: more values follow in the same array.
 */
static void emit_values(const reg_t *values, unsigned int count, unsigned int digits,
                        bool more)
{
    unsigned int per_line = 1;
    unsigned int i;

    while (8 + (digits + 4) * per_line * 2 <= 80) {
        per_line *= 2;
    }
    for (i = 0; i < count; i++) {
        const char *sep = i + 1 < count ? ((i + 1) % per_line ? ", " : ",\n")
                                         : (more ? ",\n" : "\n");
        emit("%s%s", hex(values[i], digits), sep);
    }
}

/* Rust can put the interleaved lookups in a separately compiled table. */
static void emit_table_parts(const struct gen *g, unsigned int first, unsigned int count)
{
    struct table_layout l = table_layout(g);
    unsigned int entries = 1u << l.value_bits;
    reg_t values[256];
    unsigned int part, i;

    if (g->rust) {
        emit("#[rustfmt::skip]\n"
             "static TABLE: [${type}; %u] = [\n", count * entries);
    } else {
        emit("const ${table_type} ${table}[%u] = {\n", table_size(g));
    }
    for (part = first; part < first + count; part++) {
        if (l.parts > 1) {
            unsigned int zeros = part_zero_bits(l, part);
            const char *what = l.value_bits == 4 ? "nibble" : "byte";

            if (zeros == 0) {
                emit("%s/* %s */\n", part ? "\n" : "", what);
            } else if (l.value_bits == 4) {
                emit("\n/* %s followed by %u zero bits */\n", what, zeros);
            } else {
                emit("%s/* %s followed by %u zero byte%s */\n", part == first ? "" : "\n",
                     what, zeros / 8,
                     zeros > 8 ? "s" : "");
            }
        }
        for (i = 0; i < entries; i++) {
            values[i] = table_entry(g, i, l.value_bits, part_zero_bits(l, part));
        }
        emit_values(values, entries, g->tbits / 4, part + 1 < first + count);
    }
    emit(g->rust ? "];\n" : "};\n");
}

/* The body of name_next(): add one byte to the CRC */
static void emit_next_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    const char *e;

    /* XOR the byte into the register: at the bottom with refin, else at the top */
    if (g->algo == ALGO_BITWISE || g->algo == ALGO_NIBBLE || g->algo == ALGO_NIBBLE2) {
        if (m->refin || t == 8) {
            emit("crc ^= byte;\n");
        } else if (t == 16 && !g->custom_type) {
            /* Promote to unsigned before shifting on targets with 16-bit int. */
            emit("crc ^= (uint16_t)((uint16_t)byte << 8);\n");
        } else {
            emit("crc ^= (${type})byte << %u;\n", t - 8);
        }
    }

    switch (g->algo) {
    case ALGO_BITWISE:
        emit("for (int i = 0; i < 8; i++) {\n");
        if (m->refin) {
            e = str("(crc & 1) ? (crc >> 1) ^ %s : crc >> 1",
                    rconst(g, reflect(m->poly, m->width)));
        } else {
            const char *shl = crc_shl(g, 1);
            e = str("(crc & %s) ? %s ^ %s : %s", rconst(g, (reg_t)1 << (t - 1)), shl,
                    rconst(g, m->poly << g->shift), shl);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("}\n");
        emit("return crc;\n");
        break;

    case ALGO_NIBBLE:
        if (m->refin) {
            e = str("(crc >> 4) ^ ${table}[crc & 0xf]");
        } else {
            e = str("%s ^ ${table}[crc >> %u]", crc_shl(g, 4), t - 4);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("crc = %s;\n", cast(g, e));
        emit("return crc;\n");
        break;

    case ALGO_NIBBLE2:
        if (m->refin && t == 8) {
            e = str("${table}[crc >> 4] ^ ${table}[(crc & 0xf) + 16]");
        } else if (m->refin) {
            e = str("(crc >> 8) ^ ${table}[(crc >> 4) & 0xf] ^ ${table}[(crc & 0xf) + 16]");
        } else if (t == 8) {
            e = str("${table}[crc & 0xf] ^ ${table}[(crc >> 4) + 16]");
        } else {
            e = str("%s ^ ${table}[(crc >> %u) & 0xf] ^ ${table}[(crc >> %u) + 16]",
                    crc_shl(g, 8), t - 8, t - 4);
        }
        emit("crc = %s;\n", cast(g, e));
        emit("return crc;\n");
        break;

    case ALGO_BYTE:
    case ALGO_WORD:
    case ALGO_INTERLEAVED:
    case ALGO_CLMUL:
        /* 256-entry table, or the first 256 entries of a larger table */
        if (t == 8) {
            e = str("${table}[crc ^ byte]");
        } else if (m->refin) {
            e = str("(crc >> 8) ^ ${table}[(crc ^ byte) & 0xff]");
        } else {
            e = str("%s ^ ${table}[(crc >> %u) ^ byte]", crc_shl(g, 8), t - 8);
        }
        emit("return %s;\n", cast(g, e));
        break;
    }
}

/* The body of name_next4() for 8-bit registers: add the bytes p[0..3] */
static void emit_next4_bytes(void)
{
    emit("return (${type})(\n"
         "\t${table}[0x300 + (crc ^ p[0])] ^\n"
         "\t${table}[0x200 + p[1]] ^\n"
         "\t${table}[0x100 + p[2]] ^\n"
         "\t${table}[p[3]]);\n");
}

/*
 * The body of name_next4() for wider registers: add a 32-bit word, first
 * byte in the low bits with refin, else in the high bits
 */
static void emit_next4_word(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *var = "x";
    unsigned int bits = 32;
    const char *e = "";
    unsigned int k;

    if (g->tbits == 64) {
        /* Half of the register meets the word; the other half shifts on */
        var = "crc";
        bits = 64;
        if (m->refin) {
            emit("crc ^= w;\n");
            e = "(crc >> 32) ^\n\t";
        } else {
            emit("crc ^= (${type})w << 32;\n");
            e = str("%s ^\n\t", crc_shl(g, 32));
        }
    } else if (g->tbits == 32 && !g->custom_type) {
        emit("uint32_t x = crc ^ w;\n\n");
    } else if (m->refin || g->tbits == 32) {
        emit("uint32_t x = (uint32_t)crc ^ w;\n\n");
    } else {
        emit("uint32_t x = ((uint32_t)crc << %u) ^ w;\n\n", 32 - g->tbits);
    }

    /* Four independent lookups */
    for (k = 0; k < 4; k++) {
        e = str("%s%s%s", e, lookup(3 - k, register_byte(g, var, bits, k)),
                k < 3 ? " ^\n\t" : "");
    }
    if (g->narrow) {
        emit("return (${type})(\n\t%s);\n", e);
    } else {
        emit("return\n\t%s;\n", e);
    }
}

/*
 * The interleaved algorithm: interleave CRCs are calculated at once, on the
 * words of groups of interleave 64-bit words, as described by Kadatch and
 * Jenkins (2010), section 4.11. The CRCs, and the CRC while it is added a
 * word at a time, are held in uint64_t, in the same layout as the register:
 * in the top bits without refin.
 */

/*
 * The body of a function that adds a word to a CRC: c is the CRC XORed with
 * the word. The eight lookups are in parts first_part to first_part + 7.
 */
static void emit_word_step(const struct gen *g, unsigned int first_part)
{
    const char *e = "";
    unsigned int k;

    for (k = 0; k < 8; k++) {
        e = str("%s%s%s", e, lookup(first_part + 7 - k, register_byte(g, "c", 64, k)),
                k < 7 ? " ^\n\t" : "");
    }
    if (g->tbits == 64 && !g->narrow) {
        emit("return\n\t%s;\n", e);
    } else if (g->tbits == 64 || g->m.refin) {
        emit("return (uint64_t)(\n\t%s);\n", e);
    } else {
        emit("return (uint64_t)(\n\t%s) << %u;\n", e, 64 - g->tbits);
    }
}

static void emit_interleaved_helpers(const struct gen *g)
{
    const struct model *m = &g->m;

    emit("#if defined(__GNUC__)\n"
         "#define ${NAME}_ALIGNED8(p) ((const uint8_t *)__builtin_assume_aligned((p), 8))\n"
         "#else\n"
         "#define ${NAME}_ALIGNED8(p) (p)\n"
         "#endif\n\n");
    emit("/*\n"
         " * Read 8 bytes as a %s-endian value. Compilers turn this into a\n"
         " * single load, plus a byte swap on %s-endian machines.\n"
         " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
    if (m->refin) {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] | (uint64_t)p[1] << 8 | (uint64_t)p[2] << 16 |\n"
                 "       (uint64_t)p[3] << 24 | (uint64_t)p[4] << 32 | (uint64_t)p[5] << 40 |\n"
                 "       (uint64_t)p[6] << 48 | (uint64_t)p[7] << 56;\n"
             "}\n\n");
    } else {
        emit("static inline uint64_t ${name}_load64(const uint8_t *p)\n"
             "{\n"
                 "return (uint64_t)p[0] << 56 | (uint64_t)p[1] << 48 | (uint64_t)p[2] << 40 |\n"
                 "       (uint64_t)p[3] << 32 | (uint64_t)p[4] << 24 | (uint64_t)p[5] << 16 |\n"
                 "       (uint64_t)p[6] << 8 | (uint64_t)p[7];\n"
             "}\n\n");
    }

    emit("/* Add a word to the CRC; c is the CRC XORed with the word */\n"
         "static inline uint64_t ${name}_word(uint64_t c)\n"
         "{\n");
    emit_word_step(g, 0);
    emit("}\n\n");

    if (g->interleave > 1) {
        emit("/*\n"
             " * Add a word to one of the interleaved CRCs, and skip the other %u word%s\n"
             " * of the group; c is the CRC XORed with the word\n"
             " */\n"
             "static inline uint64_t ${name}_word_skip(uint64_t c)\n"
             "{\n", g->interleave - 1, g->interleave == 2 ? "" : "s");
        emit_word_step(g, 8);
        emit("}\n\n");
    }
}

/* The register, crc, as a uint64_t in the layout of ${name}_word() */
static const char *crc_to_word(const struct gen *g)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(uint64_t)crc << %u", 64 - g->tbits);
    }
    return g->custom_type ? "(uint64_t)crc" : "crc";
}

/* And back: c, in the layout of ${name}_word(), as a register value */
static const char *crc_from_word(const struct gen *g, const char *c)
{
    if (!g->m.refin && g->tbits < 64) {
        return str("(${type})(%s >> %u)", c, 64 - g->tbits);
    }
    return g->tbits == 64 && !g->custom_type ? c : str("(${type})%s", c);
}

/* The part of name_update() that adds whole words */
static void emit_interleaved_loop(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = 8 * n;
    unsigned int j;

    emit("/* Single bytes until p is aligned for 64-bit reads */\n"
         "while (len > 0 && ((uintptr_t)p & 7) != 0) {\n"
             "crc = ${name}_next(crc, *p++);\n"
             "len--;\n"
         "}\n\n");

    emit("uint64_t c = %s;\n\n", crc_to_word(g));

    if (n > 1) {
        const char *others = "";

        for (j = 1; j < n; j++) {
            others = str("%s, c%u = 0", others, j);
        }
        emit("if (len >= %u) {\n"
                 "/* %u interleaved CRCs, one for each word of a %u-byte group */\n"
                 "uint64_t c0 = c%s;\n\n"
                 "/* All groups but the last */\n"
                 "while (len >= %u) {\n", 2 * group, n, group, others, 2 * group);
        for (j = 0; j < n; j++) {
            emit(        "c%u = ${name}_word_skip(c%u ^ ${name}_load64(${NAME}_ALIGNED8(p%s)));\n",
                         j, j, j ? str(" + %u", 8 * j) : "");
        }
        emit(            "p += %u;\n"
                         "len -= %u;\n"
                     "}\n\n"
                     "/* The last group: one CRC again, adding each interleaved CRC before its word */\n"
                     "c = ${name}_word(c0 ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n",
                     group, group);
        for (j = 1; j < n; j++) {
            emit(    "c = ${name}_word(c ^ c%u ^ ${name}_load64(${NAME}_ALIGNED8(p + %u)));\n",
                     j, 8 * j);
        }
        emit(        "p += %u;\n"
                     "len -= %u;\n"
                 "}\n", group, group);
    }

    emit("/* Whole words */\n"
         "while (len >= 8) {\n"
             "c = ${name}_word(c ^ ${name}_load64(${NAME}_ALIGNED8(p)));\n"
             "p += 8;\n"
             "len -= 8;\n"
         "}\n");
    emit("crc = %s;\n", crc_from_word(g, "c"));
}

/*
 * The clmul algorithm: carry-less multiplication, as described by Gopal et
 * al., "Fast CRC Computation for Generic Polynomials Using PCLMULQDQ
 * Instruction" (Intel, 2009). The message is a polynomial; a 128-bit block of
 * it, multiplied by x^d mod P, moves forward over the d bits that follow it,
 * without changing the CRC. Four blocks are moved forward at a time, then
 * combined. The 128 bits left are added by table, with ${name}_word(). Data
 * too short for this, and CPUs without the instructions, use the interleaved
 * code, which also adds the bytes after the last whole block.
 */

/* 16-byte blocks moved forward at a time */
#ifndef CLMUL_BLOCKS
#define CLMUL_BLOCKS 4
#endif

/* The shortest data worth carry-less multiplication */
#ifndef CLMUL_CUTOFF
#define CLMUL_CUTOFF (16 * CLMUL_BLOCKS)
#endif

#if CLMUL_BLOCKS < 1 || CLMUL_CUTOFF < 16 * CLMUL_BLOCKS
#error "name_clmul() needs CLMUL_BLOCKS blocks of 16 bytes at least"
#endif

/* x^n mod P, in normal form */
static reg_t xpow_mod(const struct model *m, unsigned int n)
{
    return feed_bits(m, 1, 0, n);
}

/*
 * The constants for moving a 128-bit block forward over distance bits:
 * x^(distance + 64) mod P for its first 64 bits and x^distance mod P for the
 * others. With refin, the block's first 64 bits are in the low lane, and the
 * constants are reflected, and one less in degree, as a reflected carry-less
 * product comes out one bit lower than the reflected product.
 */
static const char *clmul_constants(const struct gen *g, unsigned int distance)
{
    const struct model *m = &g->m;

    reg_t hi = m->refin ? reflect(xpow_mod(m, distance - 1), 64) : xpow_mod(m, distance + 64);
    reg_t lo = m->refin ? reflect(xpow_mod(m, distance + 63), 64) : xpow_mod(m, distance);

    if (g->rust) {
        return str("0x%016" PRIx64 "%016" PRIx64, hi, lo);
    }
    return str("${name}_v128_make(%s, %s)", hex(hi, 16), hex(lo, 16));
}

/*
 * The helpers that differ between CPUs, on 128-bit blocks. Without refin, a
 * block is read with its first byte as the most significant.
 */
static void emit_clmul_helpers(const struct gen *g)
{
    bool reverse = !g->m.refin;

    emit("/*\n"
         " * Carry-less multiplication where the CPU has it: PCLMULQDQ on x86-64 with\n"
         " * GCC or Clang, checked when the program runs; PMULL on 64-bit ARM when the\n"
         " * compiler targets it (with -march=armv8-a+crypto, or by default on Apple\n"
         " * CPUs), or else with Clang 19 or later, checked when the program runs;\n"
         " * that needs libgcc from GCC 14 or later, or compiler-rt, to link. Define\n"
         " * ${NAME}_NO_CLMUL to use only the tables.\n"
         " */\n");

    emit("#if defined(__x86_64__) && defined(__GNUC__) && !defined(${NAME}_NO_CLMUL)\n"
         "#define ${NAME}_CLMUL 1\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"pclmul,ssse3\")))\n"
         "#include <immintrin.h>\n\n"
         "typedef __m128i ${name}_v128;\n\n"
         "/* Whether this CPU has the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return __builtin_cpu_supports(\"pclmul\") && __builtin_cpu_supports(\"ssse3\");\n"
         "}\n\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return _mm_set_epi64x((long long)hi, (long long)lo);\n"
         "}\n\n");
    if (reverse) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "return _mm_shuffle_epi8(v, _mm_set_epi8(0, 1, 2, 3, 4, 5, 6, 7,\n"
                 "                                        8, 9, 10, 11, 12, 13, 14, 15));\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
             "{\n"
                 "return ${name}_v128_reverse(_mm_loadu_si128((const void *)p));\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline void ${name}_v128_store(uint8_t *p, ${name}_v128 v)\n"
             "{\n"
                 "_mm_storeu_si128((void *)p, ${name}_v128_reverse(v));\n"
             "}\n\n");
    } else {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
             "{\n"
                 "return _mm_loadu_si128((const void *)p);\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline void ${name}_v128_store(uint8_t *p, ${name}_v128 v)\n"
             "{\n"
                 "_mm_storeu_si128((void *)p, v);\n"
             "}\n\n");
    }
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return _mm_xor_si128(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "return _mm_xor_si128(_mm_clmulepi64_si128(a, k, 0x00),\n"
             "                     _mm_clmulepi64_si128(a, k, 0x11));\n"
         "}\n\n");

    emit("#elif defined(__aarch64__) && defined(__AARCH64EL__) && !defined(${NAME}_NO_CLMUL) && \\\n"
         "\t(defined(__ARM_FEATURE_AES) || (defined(__clang__) && __clang_major__ >= 19))\n"
         "#define ${NAME}_CLMUL 1\n"
         "#include <arm_neon.h>\n\n"
         "typedef uint64x2_t ${name}_v128;\n\n"
         "#ifdef __ARM_FEATURE_AES\n"
         "#define ${NAME}_CLMUL_TARGET\n\n"
         "/* The compiler targets a CPU with the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return 1;\n"
         "}\n"
         "#else\n"
         "#define ${NAME}_CLMUL_TARGET __attribute__((target(\"+aes\")))\n\n"
         "/* Whether this CPU has the instructions */\n"
         "static inline int ${name}_have_clmul(void)\n"
         "{\n"
             "return __builtin_cpu_supports(\"aes\");\n"
         "}\n"
         "#endif\n\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_make(uint64_t hi, uint64_t lo)\n"
         "{\n"
             "return vcombine_u64(vcreate_u64(lo), vcreate_u64(hi));\n"
         "}\n\n");
    if (reverse) {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_reverse(${name}_v128 v)\n"
             "{\n"
                 "uint64x2_t r = vreinterpretq_u64_u8(vrev64q_u8(vreinterpretq_u8_u64(v)));\n\n"
                 "return vextq_u64(r, r, 1);\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
             "{\n"
                 "return ${name}_v128_reverse(vreinterpretq_u64_u8(vld1q_u8(p)));\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline void ${name}_v128_store(uint8_t *p, ${name}_v128 v)\n"
             "{\n"
                 "vst1q_u8(p, vreinterpretq_u8_u64(${name}_v128_reverse(v)));\n"
             "}\n\n");
    } else {
        emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_load(const uint8_t *p)\n"
             "{\n"
                 "return vreinterpretq_u64_u8(vld1q_u8(p));\n"
             "}\n\n"
             "${NAME}_CLMUL_TARGET static inline void ${name}_v128_store(uint8_t *p, ${name}_v128 v)\n"
             "{\n"
                 "vst1q_u8(p, vreinterpretq_u8_u64(v));\n"
             "}\n\n");
    }
    emit("${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_xor(${name}_v128 a, ${name}_v128 b)\n"
         "{\n"
             "return veorq_u64(a, b);\n"
         "}\n\n"
         "/* Both halves of a, multiplied by the matching halves of k, added */\n"
         "${NAME}_CLMUL_TARGET static inline ${name}_v128 ${name}_v128_advance(${name}_v128 a, ${name}_v128 k)\n"
         "{\n"
             "poly64x2_t pa = vreinterpretq_p64_u64(a);\n"
             "poly64x2_t pk = vreinterpretq_p64_u64(k);\n"
             "poly128_t lo = vmull_p64(vgetq_lane_p64(pa, 0), vgetq_lane_p64(pk, 0));\n"
             "poly128_t hi = vmull_high_p64(pa, pk);\n\n"
             "return veorq_u64(vreinterpretq_u64_p128(lo), vreinterpretq_u64_p128(hi));\n"
         "}\n\n"
         "#endif\n\n");
}

/* name_clmul(): the same for every CPU, on the helpers above */
static void emit_clmul_function(const struct gen *g)
{
    unsigned int b = CLMUL_BLOCKS;
    unsigned int j;

    emit("#ifdef ${NAME}_CLMUL\n"
         "/*\n"
         " * Add n bytes, a multiple of 16 and at least %u, to the CRC c, held as for\n"
         " * ${name}_word(). The CRC is added to the first block; blocks of 128 bits\n"
         " * are then multiplied forward over the blocks that follow, and combined\n"
         " * into one. Its 128 bits are added by table to a zero CRC.\n"
         " */\n"
         "${NAME}_CLMUL_TARGET static uint64_t ${name}_clmul(uint64_t c, const uint8_t *p, size_t n)\n"
         "{\n", 16 * b);
    emit(    "const ${name}_v128 k%u = %s;\n", 128 * b, clmul_constants(g, 128 * b));
    if (b > 1) {
        emit("const ${name}_v128 k128 = %s;\n", clmul_constants(g, 128));
    }
    emit(    "${name}_v128 a0 = ${name}_v128_xor(${name}_v128_load(p), ${name}_v128_make(%s));\n",
             g->m.refin ? "0, c" : "c, 0");
    for (j = 1; j < b; j++) {
        emit("${name}_v128 a%u = ${name}_v128_load(p + %u);\n", j, 16 * j);
    }
    emit(    "uint8_t bytes[16];\n\n"
             "p += %u;\n"
             "n -= %u;\n\n"
             "/* %u blocks at a time, each multiplied forward over the %u that follow */\n"
             "while (n >= %u) {\n", 16 * b, 16 * b, b, b, 16 * b);
    for (j = 0; j < b; j++) {
        emit(    "a%u = ${name}_v128_xor(${name}_v128_advance(a%u, k%u), ${name}_v128_load(p%s));\n",
                 j, j, 128 * b, j ? str(" + %u", 16 * j) : "");
    }
    emit(        "p += %u;\n"
                 "n -= %u;\n"
             "}\n\n", 16 * b, 16 * b);
    if (b > 1) {
        emit("/* Combined into one block */\n");
        for (j = 1; j < b; j++) {
            emit("a0 = ${name}_v128_xor(${name}_v128_advance(a0, k128), a%u);\n", j);
        }
        emit("\n");
    }
    emit(    "/* The remaining blocks */\n"
             "while (n >= 16) {\n"
                 "a0 = ${name}_v128_xor(${name}_v128_advance(a0, k128), ${name}_v128_load(p));\n"
                 "p += 16;\n"
                 "n -= 16;\n"
             "}\n\n"
             "/* The 128 bits left, added by table to a zero CRC */\n"
             "${name}_v128_store(bytes, a0);\n"
             "c = ${name}_word(${name}_load64(bytes));\n"
             "return ${name}_word(c ^ ${name}_load64(bytes + 8));\n"
         "}\n"
         "#endif\n\n");
}

/* The part of name_update() that uses carry-less multiplication */
static void emit_clmul_update(const struct gen *g)
{
    emit("#ifdef ${NAME}_CLMUL\n"
         "/* Carry-less multiplication for long data, where the CPU has it */\n"
         "if (len >= %u && ${name}_have_clmul()) {\n"
             "size_t n = len & ~(size_t)15;\n\n"
             "crc = %s;\n"
             "p += n;\n"
             "len -= n;\n"
         "}\n"
         "#endif\n", CLMUL_CUTOFF,
         crc_from_word(g, str("${name}_clmul(%s, p, n)", crc_to_word(g))));
}

static reg_t init_register(const struct gen *g)
{
    const struct model *m = &g->m;

    return m->refin ? reflect(m->init, m->width) : m->init << g->shift;
}

static void emit_final_body(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int t = g->tbits;
    bool shift = g->shift && !m->refin;
    const char *e;

    if (m->refin != m->refout) {
        /* Bit-reverse all tbits bits of the register */
        static const reg_t masks[] = {
            0x5555555555555555, 0x3333333333333333, 0x0f0f0f0f0f0f0f0f,
            0x00ff00ff00ff00ff, 0x0000ffff0000ffff, 0x00000000ffffffff
        };
        unsigned int s, i;

        emit("/* Reflect the register, since refin != refout */\n");
        for (s = 1, i = 0; s < t; s *= 2, i++) {
            const char *mask = rconst(g, masks[i] & g->tmask);
            e = str("((crc >> %u) & %s) | ((crc & %s) << %u)", s, mask, mask, s);
            emit("crc = %s;\n", cast(g, e));
        }
        /* The reflected register is aligned the other way */
        shift = g->shift && m->refin;
    }

    if (shift && m->xorout) {
        emit("return %s;\n", cast(g, str("(crc >> %u) ^ %s", g->shift, rconst(g, m->xorout))));
    } else if (shift) {
        emit("return %s;\n", cast(g, str("crc >> %u", g->shift)));
    } else if (m->xorout) {
        emit("return %s;\n", cast(g, str("crc ^ %s", rconst(g, m->xorout))));
    } else {
        emit("return crc;\n");
    }
}

static void emit_notice(void)
{
    emit(" * Code generated with universal_crc version " VERSION " by " AUTHOR "\n"
         " * https://www.mcgougan.se/universal_crc\n"
         " *\n"
         " * This generated code is free to use, copy, modify and distribute for\n"
         " * any purpose, without conditions. It is provided as is, without\n"
         " * warranty of any kind.\n");
}

static void emit_header_comment(const struct gen *g)
{
    const struct model *m = &g->m;
    const struct catalogue_entry *e = match_model(m);
    unsigned int digits = (m->width + 3) / 4;
    size_t i;

    emit("/*\n * ${name}.%s\n *\n", g->rust ? "rs" : "h");
    if (e) {
        emit(" * %s", e->name);
        if (*e->aliases) {
            const char *a;
            emit(", also known as ");
            for (a = e->aliases; *a; a++) {
                emit(*a == ',' ? ", " : "%c", *a);
            }
        }
        emit("\n *\n");
    }
    emit_notice();
    emit(" *\n"
         " * Command line:\n");
    emit(" *   %s\n *\n", g->command);
    emit(" * CRC parameters, as named in the CRC catalogue\n"
         " * (https://reveng.sourceforge.io/crc-catalogue/):\n");
    emit(" *   width    %u\n", m->width);
    emit(" *   poly     %s\n", hex(m->poly, digits));
    emit(" *   init     %s\n", hex(m->init, digits));
    emit(" *   refin    %s\n", m->refin ? "true" : "false");
    emit(" *   refout   %s\n", m->refout ? "true" : "false");
    emit(" *   xorout   %s\n", hex(m->xorout, digits));
    emit(" *   check    %s (the CRC of the ASCII string \"123456789\")\n",
         hex(crc_check(m), digits));
    emit(" *   residue  %s\n *\n", hex(crc_residue(m), digits));
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        if (algorithms[i].algo == g->algo) {
            emit(" * Algorithm: %s, %s\n *\n", algorithms[i].name, algorithms[i].description);
        }
    }
    if (g->rust) {
        if (g->algo == ALGO_CLMUL) {
            emit(" * Rust selects acceleration at compile time. Enable pclmulqdq on x86-64\n"
                 " * or aes on ARM64. Other targets use the interleaved implementation.\n *\n");
        }
        emit(" * Use calc(data) or pass the state from init() through update() or next()\n"
             " * and call finalize(state) once. All functions use core only.\n"
             " */\n\n");
        return;
    }
    emit(" * Usage, all at once:\n"
         " *   ${type} crc = ${name}_calc(data, len);\n"
         " *\n"
         " * or in pieces:\n"
         " *   ${type} crc = ${name}_init();\n"
         " *   crc = ${name}_update(crc, data1, len1);\n"
         " *   crc = ${name}_update(crc, data2, len2);\n"
         " *   crc = ${name}_final(crc);\n"
         " *\n"
         " * The values between ${name}_init() and ${name}_final() are internal state, not\n"
         " * CRC values. ${name}_next() adds a single byte.\n"
         " */\n\n");
}

static void emit_include(const struct gen *g)
{
    if (g->stdout_mode) {
        /* Lets the concatenated output compile as a single file */
        emit("#ifndef ${NAME}_H\n#include \"${name}.h\"\n#endif\n");
    } else {
        emit("#include \"${name}.h\"\n");
    }
}

static void emit_header(const struct gen *g)
{
    emit_header_comment(g);
    emit("#ifndef ${NAME}_H\n#define ${NAME}_H\n\n");
    emit("#include <stddef.h>\n#include <stdint.h>\n\n");
    emit("#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n");

    if (table_size(g)) {
        emit("extern const ${table_type} ${table}[%u];\n\n", table_size(g));
    }

    if (g->shift && !g->m.refin) {
        emit("/* Start a CRC calculation; the register is the top %u bits of the value */\n",
             g->m.width);
    } else {
        emit("/* Start a CRC calculation */\n");
    }
    emit("static inline ${type} ${name}_init(void)\n{\n");
    emit("return %s;\n}\n\n", rconst(g, init_register(g)));

    emit("/* Add one byte */\n");
    emit("static inline ${type} ${name}_next(${type} crc, uint8_t byte)\n{\n");
    emit_next_body(g);
    emit("}\n\n");

    emit("/* Add len bytes */\n");
    emit("${type} ${name}_update(${type} crc, const void *data, size_t len);\n\n");

    emit("/* Finish the calculation; returns the CRC */\n");
    emit("static inline ${type} ${name}_final(${type} crc)\n{\n");
    emit_final_body(g);
    emit("}\n\n");

    emit("/* The CRC of len bytes */\n");
    emit("${type} ${name}_calc(const void *data, size_t len);\n\n");

    emit("#ifdef __cplusplus\n}\n#endif\n\n#endif /* ${NAME}_H */\n");
}

static void emit_source(const struct gen *g)
{
    const struct model *m = &g->m;
    /*
     * The word algorithm reads 32-bit words, except for registers of 8 bits
     * or less, where indexing with the single bytes is faster
     */
    bool word = g->algo == ALGO_WORD && g->tbits > 8;
    bool bytes4 = g->algo == ALGO_WORD && g->tbits == 8;
    bool interleaved = g->algo == ALGO_INTERLEAVED || g->algo == ALGO_CLMUL;
    bool clmul = g->algo == ALGO_CLMUL;

    emit("/*\n * ${name}.c\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit_include(g);
    emit("\n");

    if (table_size(g)) {
        emit_table_parts(g, 0, table_layout(g).parts);
        emit("\n");
    }

    if (word) {
        emit("#if defined(__GNUC__)\n"
             "#define ${NAME}_ALIGNED4(p) ((const uint8_t *)__builtin_assume_aligned((p), 4))\n"
             "#else\n"
             "#define ${NAME}_ALIGNED4(p) (p)\n"
             "#endif\n\n");
        emit("/*\n"
             " * Read 4 bytes as a %s-endian value. Compilers turn this into a\n"
             " * single load, plus a byte swap on %s-endian machines.\n"
             " */\n", m->refin ? "little" : "big", m->refin ? "big" : "little");
        if (m->refin) {
            emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
                 "{\n"
                     "return (uint32_t)p[0] | (uint32_t)p[1] << 8 |\n"
                     "       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;\n"
                 "}\n\n");
        } else {
            emit("static inline uint32_t ${name}_load32(const uint8_t *p)\n"
                 "{\n"
                     "return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |\n"
                     "       (uint32_t)p[2] << 8 | (uint32_t)p[3];\n"
                 "}\n\n");
        }
        emit("/* Add 4 bytes, read with ${name}_load32() */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, uint32_t w)\n{\n");
        emit_next4_word(g);
        emit("}\n\n");
    } else if (interleaved) {
        emit_interleaved_helpers(g);
        if (clmul) {
            emit_clmul_helpers(g);
            emit_clmul_function(g);
        }
    } else if (bytes4) {
        emit("/* Add 4 bytes */\n");
        emit("static inline ${type} ${name}_next4(${type} crc, const uint8_t *p)\n{\n");
        emit_next4_bytes();
        emit("}\n\n");
    }

    emit("${type} ${name}_update(${type} crc, const void *data, size_t len)\n"
         "{\n"
             "const uint8_t *p = (const uint8_t *)data;\n\n");
    if (word) {
        emit(    "/* Single bytes until p is aligned for 32-bit reads */\n"
                 "while (len > 0 && ((uintptr_t)p & 3) != 0) {\n"
                     "crc = ${name}_next(crc, *p++);\n"
                     "len--;\n"
                 "}\n"
                 "while (len >= 4) {\n"
                     "crc = ${name}_next4(crc, ${name}_load32(${NAME}_ALIGNED4(p)));\n"
                     "p += 4;\n"
                     "len -= 4;\n"
                 "}\n");
    } else if (bytes4) {
        emit(    "while (len >= 4) {\n"
                     "crc = ${name}_next4(crc, p);\n"
                     "p += 4;\n"
                     "len -= 4;\n"
                 "}\n");
    } else if (interleaved) {
        if (clmul) {
            emit_clmul_update(g);
        }
        emit_interleaved_loop(g);
    }
    if (word || bytes4 || interleaved) {
        emit(    "while (len > 0) {\n"
                     "crc = ${name}_next(crc, *p++);\n"
                     "len--;\n"
                 "}\n");
    } else {
        emit(    "for (size_t i = 0; i < len; i++) {\n"
                     "crc = ${name}_next(crc, p[i]);\n"
                 "}\n");
    }
    emit(        "return crc;\n"
         "}\n\n");

    emit("${type} ${name}_calc(const void *data, size_t len)\n"
         "{\n"
             "return ${name}_final(${name}_update(${name}_init(), data, len));\n"
         "}\n");
}

/* Deterministic pseudo-random bytes for the test data (splitmix64) */
static uint64_t random_next(uint64_t *state)
{
    uint64_t z = (*state += 0x9e3779b97f4a7c15);

    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

#define TEST_OFFSETS 8
#define TEST_INTERLEAVED_LENGTHS(interleave) (4 * 8 * (interleave) + 9)
#define TEST_CLMUL_LENGTHS (CLMUL_CUTOFF + 3 * 16 * CLMUL_BLOCKS + 3 * 16 + 16)
#define TEST_MAX_LENGTHS (TEST_INTERLEAVED_LENGTHS(8) > TEST_CLMUL_LENGTHS ? \
                          TEST_INTERLEAVED_LENGTHS(8) : TEST_CLMUL_LENGTHS)

/*
 * The lengths tested: 0 to 72 bytes; for the interleaved algorithm, enough
 * for the alignment, three groups and a tail; for clmul, enough for three
 * rounds of blocks, remaining blocks and a tail, and the interleaved code
 */
static unsigned int test_lengths(const struct gen *g)
{
    unsigned int interleaved = TEST_INTERLEAVED_LENGTHS(g->interleave);
    unsigned int clmul = TEST_CLMUL_LENGTHS;

    switch (g->algo) {
    case ALGO_INTERLEAVED:
        return interleaved;
    case ALGO_CLMUL:
        return interleaved > clmul ? interleaved : clmul;
    default:
        return 73;
    }
}

static void test_data(const struct model *m, uint8_t *data, unsigned int size)
{
    uint64_t state = m->width ^ m->poly * 3 ^ m->init * 5 ^ m->xorout * 7 ^
                     (uint64_t)m->refin << 62 ^ (uint64_t)m->refout << 63;
    unsigned int i;

    for (i = 0; i < size; i++) {
        data[i] = (uint8_t)random_next(&state);
    }
}

static void emit_test_vectors(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int size = TEST_OFFSETS + lengths;
    uint8_t data[TEST_OFFSETS + TEST_MAX_LENGTHS];
    reg_t values[TEST_OFFSETS + TEST_MAX_LENGTHS];
    unsigned int digits = (m->width + 3) / 4;
    unsigned int i, off, len;

    test_data(m, data, size);
    for (i = 0; i < size; i++) {
        values[i] = data[i];
    }

    if (g->rust) {
        emit("#[rustfmt::skip]\nstatic DATA: [u8; %u] = [\n", size);
    } else {
        emit("static const uint8_t test_data[%u] = {\n", size);
    }
    emit_values(values, size, 2, false);
    if (g->rust) {
        emit("];\n\n#[rustfmt::skip]\nstatic EXPECTED: [[${type}; %u]; %u] = [\n", lengths, TEST_OFFSETS);
    } else {
        emit("};\n\n/* CRC of test_data[offset] to test_data[offset + length - 1] */\n");
        emit("static const ${type} expected[%u][%u] = {\n", TEST_OFFSETS, lengths);
    }
    for (off = 0; off < TEST_OFFSETS; off++) {
        for (len = 0; len < lengths; len++) {
            values[len] = crc_reference(m, data + off, len);
        }
        emit(g->rust ? "[\n" : "{\n");
        emit_values(values, lengths, digits, false);
        emit(g->rust ? "]%s\n" : "}%s\n", off + 1 < TEST_OFFSETS ? "," : "");
    }
    emit(g->rust ? "];\n\n" : "};\n\n");
}

static void emit_test(const struct gen *g)
{
    const struct model *m = &g->m;
    unsigned int lengths = test_lengths(g);
    unsigned int digits = (m->width + 3) / 4;

    emit("/*\n * ${name}_test.c - checks ${name}.c against the reference implementation\n"
         " * in universal_crc\n");
    if (!g->stdout_mode) {
        emit(" *\n");
        emit_notice();
    }
    emit(" */\n\n");
    emit("#include <stdio.h>\n\n");
    emit_include(g);
    emit("\n");

    emit_test_vectors(g);

    emit("static int errors;\n\n"
         "static void test(int ok, const char *what, size_t offset, size_t length)\n"
         "{\n"
             "if (!ok && errors++ < 10) {\n"
                 "printf(\"FAIL: %%s, offset %%u, length %%u\\n\",\n"
                 "       what, (unsigned int)offset, (unsigned int)length);\n"
             "}\n"
         "}\n\n");

    emit("int main(void)\n"
         "{\n"
             "test(${name}_calc(\"123456789\", 9) == %s, \"check value\", 0, 9);\n\n"
             "for (size_t offset = 0; offset < %u; offset++) {\n"
                 "for (size_t length = 0; length < %u; length++) {\n"
                     "const uint8_t *p = test_data + offset;\n"
                     "${type} want = expected[offset][length];\n"
                     "${type} crc;\n\n"
                     "test(${name}_calc(p, length) == want, \"calc\", offset, length);\n\n"
                     "crc = ${name}_init();\n"
                     "for (size_t i = 0; i < length; i++) {\n"
                         "crc = ${name}_next(crc, p[i]);\n"
                     "}\n"
                     "test(${name}_final(crc) == want, \"next\", offset, length);\n\n"
                     "for (size_t cut = 0; cut <= length; cut++) {\n"
                         "crc = ${name}_update(${name}_init(), p, cut);\n"
                         "crc = ${name}_update(crc, p + cut, length - cut);\n"
                         "test(${name}_final(crc) == want, \"update in two parts\",\n"
                         "     offset, length);\n"
                     "}\n"
                 "}\n"
             "}\n\n"
             "printf(errors ? \"FAIL\\n\" : \"OK\\n\");\n"
             "return errors ? 1 : 0;\n"
         "}\n", hex(crc_check(m), digits), TEST_OFFSETS, lengths);
}

/*
 * Rust modules. The register layout, tables, folding constants and reference
 * results are shared with C. The module supplies the namespace for the API.
 */
static void emit_rust_next(const struct gen *g)
{
    bool right = g->m.refin;
    unsigned int t = g->tbits;
    const char *op = right ? ">>" : "<<";
    const char *poly = rconst(g, right ? reflect(g->m.poly, g->m.width) : g->m.poly << g->shift);

    emit("/// Add one byte to the running state.\n"
         "#[inline]\n"
         "pub const fn next(crc: ${type}, byte: u8) -> ${type} {\n");
    emit(g->algo == ALGO_BITWISE ? "let mut crc = crc ^ " : "let x = crc ^ ");
    if (t == 8) {
        emit("byte;\n");
    } else if (right) {
        emit("byte as ${type};\n");
    } else {
        emit("((byte as ${type}) << %u);\n", t - 8);
    }
    switch (g->algo) {
    case ALGO_BITWISE:
        emit("let mut i = 0;\n"
             "while i < 8 {\n"
             "let bit = crc & %s;\n"
             "let feedback = if bit != 0 { %s } else { 0 };\n"
             "crc = (crc %s 1) ^ feedback;\n"
             "i += 1;\n"
             "}\n"
             "crc\n", right ? "1" : rconst(g, (reg_t)1 << (t - 1)), poly, op);
        break;
    case ALGO_NIBBLE:
        for (unsigned int i = 0; i < 2; i++) {
            emit("%s(x %s 4) ^ TABLE[(%s) as usize]%s\n", i ? "" : "let x = ", op,
                 right ? "x & 15" : str("x >> %u", t - 4), i ? "" : ";");
        }
        break;
    case ALGO_NIBBLE2:
        if (t > 8) emit("(x %s 8) ^ ", op);
        emit("TABLE[(%s) as usize] ^ TABLE[16 + (%s) as usize]\n",
             right ? "(x >> 4) & 15" : t == 8 ? "x & 15" : str("(x >> %u) & 15", t - 8),
             right ? "x & 15" : str("x >> %u", t - 4));
        break;
    default:
        if (t == 8) {
            emit("TABLE[x as usize]\n");
        } else {
            emit("(x %s 8) ^ TABLE[(%s) as usize]\n", op,
                 right ? "x & 255" : str("x >> %u", t - 8));
        }
    }
    emit("}\n\n");
}

/* Split the input word in message order, so each table index fits in a byte. */
static void emit_rust_word(const struct gen *g, unsigned int bytes, unsigned int part)
{
    const char *endian = g->m.refin ? "le" : "be";
    unsigned int shift = !g->m.refin && bytes == 8 ? 64 - g->tbits : 0;
    unsigned int i;

    emit("#[inline]\n"
         "fn %s(x: u%u) -> %s {\n",
         part ? "word_skip" : "word", bytes * 8, bytes == 8 ? "u64" : g->crc_type);
    if (part) {
        emit_table_parts(g, part, 8);
        emit("\n");
    }
    emit("let b = x.to_%s_bytes();\n", endian);
    if (bytes == 8 && g->tbits < 64) emit("let crc = ");
    for (i = 0; i < bytes; i++) {
        unsigned int base = (bytes - i - 1) * 256;
        emit("%sTABLE[%sb[%u] as usize]%s\n", i ? "\t^ " : "",
             base ? str("%u + ", base) : "", i, i + 1 < bytes ? "" :
             bytes == 8 && g->tbits < 64 ? ";" : "");
    }
    if (bytes == 8 && g->tbits < 64) {
        emit("%s\n", shift ? str("(crc as u64) << %u", shift) : "crc as u64");
    }
    emit("}\n\n");
}

/* Compile-time dispatch keeps the generated module usable without std. */
#define RUST_X86(i) i "target_arch = \"x86_64\",\n" i "target_feature = \"pclmulqdq\",\n" \
                    i "target_feature = \"sse2\"\n"
#define RUST_ARM(i) i "target_arch = \"aarch64\",\n" i "target_feature = \"aes\",\n" \
                    i "target_feature = \"neon\"\n"
#define RUST_FEATURES "any(\n\tall(\n" RUST_X86("\t\t") "\t),\n\tall(\n" RUST_ARM("\t\t") "\t)\n)"
#define RUST_CLMUL "#[cfg(" RUST_FEATURES ")]\n"
#define RUST_NO_CLMUL "#[cfg(not(" RUST_FEATURES "))]\n"

/* After folding, fewer than 16 bytes remain. Shorter inputs can only
 * interleave if two groups fit below the folding threshold. */
static bool rust_skip_only_in_fallback(const struct gen *g)
{
    return g->algo == ALGO_CLMUL && 16 * g->interleave >= CLMUL_CUTOFF;
}

static void emit_rust_interleaved(const struct gen *g)
{
    unsigned int n = g->interleave;
    unsigned int group = n * 8;

    if (n > 1) {
        if (rust_skip_only_in_fallback(g)) emit(RUST_NO_CLMUL);
        emit("let data = {\n"
             "let mut data = data;\n"
             "if data.len() >= %u {\n"
             "let mut lanes = [0u64; %u];\n"
             "lanes[0] = c;\n"
             "while data.len() >= %u {\n"
             "let (group, rest) = data.split_at(%u);\n"
             "for (lane, bytes) in lanes.iter_mut().zip(group.chunks_exact(8)) {\n"
             "*lane = word_skip(*lane ^ load(bytes));\n"
             "}\n"
             "data = rest;\n"
             "}\n"
             "let (last, rest) = data.split_at(%u);\n"
             "c = 0;\n"
             "for (lane, bytes) in lanes.iter().zip(last.chunks_exact(8)) {\n"
             "c = word(c ^ *lane ^ load(bytes));\n"
             "}\n"
             "data = rest;\n"
             "}\n"
             "data\n"
             "};\n", group * 2, n, group * 2, group, group);
    }
    emit("let mut words = data.chunks_exact(8);\n"
         "for bytes in &mut words {\n"
         "c = word(c ^ load(bytes));\n"
         "}\n");
}

static void emit_rust_clmul(const struct gen *g)
{
    const char *endian = g->m.refin ? "le" : "be";
    unsigned int b = CLMUL_BLOCKS;

    emit(RUST_CLMUL
         "fn fold(c: u64, data: &[u8]) -> u64 {\n"
         "#[inline]\n"
         "fn block(bytes: &[u8]) -> u128 {\n"
         "u128::from_%s_bytes(bytes.try_into().unwrap())\n"
         "}\n\n", endian);
    emit("#[cfg(all(\n" RUST_X86("\t") "))]\n"
         "#[inline]\n"
         "fn advance(x: u128, k: u128) -> u128 {\n"
         "use core::arch::x86_64::*;\n"
         "// SAFETY: cfg above requires both SSE2 and PCLMULQDQ.\n"
         "// Both types hold 128 bits with no padding or invalid bit patterns.\n"
         "unsafe {\n"
         "let a = core::mem::transmute::<u128, __m128i>(x);\n"
         "let b = core::mem::transmute::<u128, __m128i>(k);\n"
         "let lo = _mm_clmulepi64_si128::<0x00>(a, b);\n"
         "let hi = _mm_clmulepi64_si128::<0x11>(a, b);\n"
         "core::mem::transmute::<__m128i, u128>(_mm_xor_si128(lo, hi))\n"
         "}\n"
         "}\n\n"
         "#[cfg(all(\n" RUST_ARM("\t") "))]\n"
         "#[inline]\n"
         "fn advance(x: u128, k: u128) -> u128 {\n"
         "use core::arch::aarch64::vmull_p64;\n"
         "// SAFETY: cfg above requires NEON and AES (including PMULL).\n"
         "unsafe { vmull_p64(x as u64, k as u64) ^ vmull_p64((x >> 64) as u64, (k >> 64) as u64) }\n"
         "}\n\n");
    emit("const GROUP: u128 = %s;\n"
         "const SINGLE: u128 = %s;\n"
         "let mut groups = data.chunks_exact(%u);\n"
         "let mut lanes = [0u128; %u];\n"
         "lanes[0] = %s;\n"
         "let first = groups.next().unwrap();\n"
         "for (lane, bytes) in lanes.iter_mut().zip(first.chunks_exact(16)) {\n"
         "*lane ^= block(bytes);\n"
         "}\n"
         "for group in &mut groups {\n"
         "for (lane, bytes) in lanes.iter_mut().zip(group.chunks_exact(16)) {\n"
         "*lane = advance(*lane, GROUP) ^ block(bytes);\n"
         "}\n"
         "}\n"
         "let mut x = lanes[0];\n"
         "for &lane in &lanes[1..] {\n"
         "x = advance(x, SINGLE) ^ lane;\n"
         "}\n"
         "for bytes in groups.remainder().chunks_exact(16) {\n"
         "x = advance(x, SINGLE) ^ block(bytes);\n"
         "}\n"
         "let bytes = x.to_%s_bytes();\n"
         "word(word(load(&bytes[..8])) ^ load(&bytes[8..]))\n"
         "}\n\n", clmul_constants(g, 128 * b), clmul_constants(g, 128), b * 16, b,
         g->m.refin ? "c as u128" : "(c as u128) << 64", endian);
}

static void emit_rust_update(const struct gen *g)
{
    bool wide = g->algo == ALGO_INTERLEAVED || g->algo == ALGO_CLMUL;
    bool right = g->m.refin;
    const char *endian = right ? "le" : "be";
    unsigned int t = g->tbits;

    if (wide) {
        emit("#[inline]\n"
             "fn load(bytes: &[u8]) -> u64 {\n"
             "u64::from_%s_bytes(bytes.try_into().unwrap())\n"
             "}\n\n", endian);
        emit_rust_word(g, 8, 0);
        if (g->interleave > 1) {
            if (rust_skip_only_in_fallback(g)) emit(RUST_NO_CLMUL);
            emit_rust_word(g, 8, 8);
        }
        if (g->algo == ALGO_CLMUL) emit_rust_clmul(g);
    } else if (g->algo == ALGO_WORD) {
        emit_rust_word(g, 4, 0);
    }
    emit("/// Add a slice to the running state.\n"
         "pub fn update(mut crc: ${type}, data: &[u8]) -> ${type} {\n");
    if (wide) {
        emit("let mut c = %s;\n", t == 64 ? "crc" :
             right ? "crc as u64" : str("(crc as u64) << %u", 64 - t));
        if (g->algo == ALGO_CLMUL) {
            emit(RUST_CLMUL
                 "let data = if data.len() >= %u {\n"
                 "let (blocks, tail) = data.split_at(data.len() & !15);\n"
                 "c = fold(c, blocks);\n"
                 "tail\n"
                 "} else {\n"
                 "data\n"
                 "};\n", CLMUL_CUTOFF);
        }
        emit_rust_interleaved(g);
        emit("crc = %s;\n", t == 64 ? "c" :
             right ? str("c as ${type}") : str("(c >> %u) as ${type}", 64 - t));
    } else if (g->algo == ALGO_WORD) {
        emit("let mut words = data.chunks_exact(4);\n"
             "for bytes in &mut words {\n"
             "let x = u32::from_%s_bytes(bytes.try_into().unwrap());\n", endian);
        if (t == 64) {
            emit("crc = (crc %s 32) ^ word(x ^ %s);\n", right ? ">>" : "<<",
                 right ? "crc as u32" : "(crc >> 32) as u32");
        } else {
            emit("crc = word(x ^ %s);\n", t == 32 ? "crc" :
                 right ? "crc as u32" : str("((crc as u32) << %u)", 32 - t));
        }
        emit("}\n");
    }
    emit("for &byte in %s {\n"
         "crc = next(crc, byte);\n"
         "}\n"
         "crc\n"
         "}\n\n", wide || g->algo == ALGO_WORD ? "words.remainder()" : "data");
}

static void emit_rust(const struct gen *g)
{
    const struct model *m = &g->m;
    const char *result = m->refin != m->refout ? "crc.reverse_bits()" : "crc";

    emit_header_comment(g);
    if (table_size(g)) {
        unsigned int parts = table_layout(g).parts;
        emit_table_parts(g, 0, parts > 8 ? 8 : parts);
        emit("\n");
    }
    emit("/// Start a new calculation.\n"
         "#[inline]\n"
         "pub const fn init() -> ${type} {\n"
         "%s\n"
         "}\n\n", rconst(g, init_register(g)));
    emit_rust_next(g);
    emit_rust_update(g);
    if (g->shift && !m->refout) {
        result = str(m->xorout ? "(%s >> %u)" : "%s >> %u", result, g->shift);
    }
    if (m->xorout) {
        result = str("%s ^ %s", result, rconst(g, m->xorout));
    }
    emit("/// Convert the running state to a CRC.\n"
         "#[inline]\n"
         "pub const fn finalize(crc: ${type}) -> ${type} {\n"
         "%s\n"
         "}\n\n"
         "/// Calculate the CRC of a complete slice.\n"
         "#[inline]\n"
         "pub fn calc(data: &[u8]) -> ${type} {\n"
         "finalize(update(init(), data))\n"
         "}\n", result);
    if (g->test) {
        emit("\n#[cfg(test)]\n"
             "mod tests {\n"
             "use super::*;\n\n");
        emit_test_vectors(g);
        emit("#[test]\n"
             "fn reference_vectors() {\n"
             "assert_eq!(calc(b\"123456789\"), %s);\n"
             "for (offset, row) in EXPECTED.iter().enumerate() {\n"
             "for (len, &want) in row.iter().enumerate() {\n"
             "let data = &DATA[offset..offset + len];\n"
             "assert_eq!(calc(data), want, \"offset {offset}, len {len}\");\n"
             "assert_eq!(finalize(data.iter().copied().fold(init(), next)), want);\n"
             "for cut in 0..=len {\n"
             "let (a, b) = data.split_at(cut);\n"
             "let state = update(init(), a);\n"
             "assert_eq!(finalize(update(state, b)), want, \"cut {cut}, len {len}\");\n"
             "}\n"
             "}\n"
             "}\n"
             "}\n"
             "}\n", hex(crc_check(m), (m->width + 3) / 4));
    }
}


/*
 * Command line
 */

static const char *progname = "universal_crc";

static void fail(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "%s: ", progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

static void usage_error(const char *fmt, ...)
{
    va_list ap;

    fprintf(stderr, "%s: ", progname);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\nTry '%s --help' for more information.\n", progname);
    exit(2);
}

static void help(void)
{
    size_t i;

    printf("universal_crc version " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n\n");
    printf("Usage: %s [OPTION]... [KEY=VALUE]...\n"
           "Generate C99 or Rust code that calculates a CRC.\n\n", progname);
    printf("CRC parameters, named as in the CRC catalogue\n"
           "(https://reveng.sourceforge.io/crc-catalogue/):\n"
           "  -m, --model=NAME      start from a catalogue model, such as CRC-32 or\n"
           "                        CRC-16/MODBUS; see --list-models\n"
           "  -w, --width=BITS      register width in bits, 1-64\n"
           "  -p, --poly=HEX        polynomial in normal form, without the x^width term\n"
           "  -i, --init=HEX        initial register value (default 0)\n"
           "      --refin[=BOOL]    take each input byte least significant bit first\n"
           "                        (default false)\n"
           "      --refout[=BOOL]   reflect the register before the final XOR\n"
           "                        (default false)\n"
           "  -x, --xorout=HEX      XORed into the result (default 0)\n"
           "      --augmented-init=HEX\n"
           "                        instead of --init: the initial register of the\n"
           "                        augmented algorithm, as some specifications give\n"
           "                        it; it is converted to init\n\n"
           "  --width and --poly are required without --model; other options override\n"
           "  the model's parameters. Hexadecimal values may have a 0x prefix.\n\n"
           "  KEY=VALUE arguments with the keys width, poly, init, refin, refout,\n"
           "  xorout, check, residue and name are also accepted, so a model from the\n"
           "  catalogue can be pasted as it is. check and residue are verified, name\n"
           "  is ignored.\n\n");
    printf("Generated code:\n"
           "      --language=LANG   c (default, also c99) or rust (one no_std module)\n"
           "  -a, --algorithm=ALGO  algorithm, see below (default byte)\n"
           "      --interleave=N    CRCs calculated at once by the interleaved\n"
           "                        algorithm, also used by clmul, 1-8 (default 4)\n"
           "      --name=NAME       C symbol prefix and output file stem (default crc)\n"
           "      --crc-type=TYPE   C only: unsigned CRC type at least as wide\n"
           "                        as the default, the smallest uintN_t that fits\n"
           "      --table-type=TYPE C only: table entry type, with the same rules\n"
           "                        (default: the CRC type)\n"
           "  -o, --output=DIR      write NAME.h and NAME.c or NAME.rs in DIR\n"
           "                        (default: one file on standard output)\n"
           "      --test            add NAME_test.c or inline Rust unit tests\n\n");
    printf("Other:\n"
           "      --list-models     list the catalogue models\n"
           "      --self-check      check the built-in models\n"
           "  -h, --help            show this help\n"
           "  -V, --version         show the version\n\n");
    printf("Algorithms:\n");
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        printf("  %-12s %s\n", algorithms[i].name, algorithms[i].description);
    }
    printf("\n"
           "  Rust clmul uses compile-time CPU features (x86-64 pclmulqdq or ARM64 aes).\n"
           "  clmul is the fastest on x86-64 and 64-bit ARM, and interleaved on other\n"
           "  out-of-order 64-bit CPUs. On 32-bit and in-order CPUs, word or byte\n"
           "  suits better: they cannot run many lookups at once, and the 64-bit\n"
           "  arithmetic and larger table cost more. Use bitwise, nibble or nibble2\n"
           "  where memory is tight.\n\n");
    printf("Examples:\n"
           "  %s --model=CRC-32 --algorithm=word\n"
           "  %s --width=16 --poly=0x1021 --init=0xffff --name=crc16\n"
           "  %s width=16 poly=0x8005 init=0xffff refin=true refout=true \\\n"
           "      xorout=0x0000 check=0x4b37\n\n",
           progname, progname, progname);
    printf("Report bugs to " CONTACT ".\n");
}

static void version(void)
{
    printf("universal_crc " VERSION "\n"
           "Copyright (C) 2011-2026 " CONTACT "\n"
           "This program is free software; you can redistribute it and/or modify\n"
           "it under the terms of the GNU General Public License as published by\n"
           "the Free Software Foundation, version 3 of the License.\n"
           "There is NO WARRANTY, to the extent permitted by law.\n\n"
           "The generated code is free to use, copy, modify and distribute for any\n"
           "purpose, without conditions.\n");
}

static void list_models(void)
{
    size_t i;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        int digits = (int)(e->width + 3) / 4;

        printf("width=%u  poly=0x%0*" PRIx64 "  init=0x%0*" PRIx64 "  refin=%s  refout=%s"
               "  xorout=0x%0*" PRIx64 "  check=0x%0*" PRIx64 "  residue=0x%0*" PRIx64
               "  name=\"%s\"",
               e->width, digits, e->poly, digits, e->init,
               e->refin ? "true" : "false", e->refout ? "true" : "false",
               digits, e->xorout, digits, e->check, digits, e->residue, e->name);
        if (*e->aliases) {
            printf("  aliases=\"%s\"", e->aliases);
        }
        printf("\n");
    }
}

static int self_check(void)
{
    size_t i;
    int errors = 0;

    for (i = 0; i < CATALOGUE_SIZE; i++) {
        const struct catalogue_entry *e = &catalogue[i];
        struct model m = entry_model(e);

        if (crc_check(&m) != e->check) {
            printf("%s: check value differs\n", e->name);
            errors++;
        }
        if (crc_residue(&m) != e->residue) {
            printf("%s: residue differs\n", e->name);
            errors++;
        }
        if (find_model(e->name) != e) {
            printf("%s: name is not unique\n", e->name);
            errors++;
        }
    }
    printf("%u models: %s\n", (unsigned int)CATALOGUE_SIZE, errors ? "FAIL" : "OK");
    return errors ? 1 : 0;
}

enum opt_id {
    OPT_MODEL, OPT_WIDTH, OPT_POLY, OPT_INIT, OPT_REFIN, OPT_REFOUT, OPT_XOROUT,
    OPT_AUGMENTED_INIT, OPT_CHECK, OPT_RESIDUE, OPT_MODEL_NAME,
    OPT_LANGUAGE, OPT_ALGORITHM, OPT_INTERLEAVE, OPT_NAME, OPT_CRC_TYPE, OPT_TABLE_TYPE, OPT_OUTPUT, OPT_TEST,
    OPT_LIST_MODELS, OPT_SELF_CHECK, OPT_HELP, OPT_VERSION
};

enum opt_arg { ARG_NONE, ARG_REQUIRED, ARG_OPTIONAL };

static const struct option_def {
    const char *name;
    char short_name;
    enum opt_arg arg;
    enum opt_id id;
} option_defs[] = {
    { "model", 'm', ARG_REQUIRED, OPT_MODEL },
    { "width", 'w', ARG_REQUIRED, OPT_WIDTH },
    { "poly", 'p', ARG_REQUIRED, OPT_POLY },
    { "init", 'i', ARG_REQUIRED, OPT_INIT },
    { "refin", 0, ARG_OPTIONAL, OPT_REFIN },
    { "refout", 0, ARG_OPTIONAL, OPT_REFOUT },
    { "xorout", 'x', ARG_REQUIRED, OPT_XOROUT },
    { "augmented-init", 0, ARG_REQUIRED, OPT_AUGMENTED_INIT },
    { "language", 0, ARG_REQUIRED, OPT_LANGUAGE },
    { "algorithm", 'a', ARG_REQUIRED, OPT_ALGORITHM },
    { "interleave", 0, ARG_REQUIRED, OPT_INTERLEAVE },
    { "name", 0, ARG_REQUIRED, OPT_NAME },
    { "crc-type", 0, ARG_REQUIRED, OPT_CRC_TYPE },
    { "table-type", 0, ARG_REQUIRED, OPT_TABLE_TYPE },
    { "output", 'o', ARG_REQUIRED, OPT_OUTPUT },
    { "test", 0, ARG_NONE, OPT_TEST },
    { "list-models", 0, ARG_NONE, OPT_LIST_MODELS },
    { "self-check", 0, ARG_NONE, OPT_SELF_CHECK },
    { "help", 'h', ARG_NONE, OPT_HELP },
    { "version", 'V', ARG_NONE, OPT_VERSION },
};

#define OPTION_COUNT (sizeof(option_defs) / sizeof(option_defs[0]))

/* Catalogue-style KEY=VALUE arguments */
static const struct {
    const char *key;
    enum opt_id id;
} key_defs[] = {
    { "width", OPT_WIDTH }, { "poly", OPT_POLY }, { "init", OPT_INIT },
    { "refin", OPT_REFIN }, { "refout", OPT_REFOUT }, { "xorout", OPT_XOROUT },
    { "check", OPT_CHECK }, { "residue", OPT_RESIDUE }, { "name", OPT_MODEL_NAME },
};

#define KEY_COUNT (sizeof(key_defs) / sizeof(key_defs[0]))

struct options {
    const char *model;
    bool have_width, have_poly, have_init, have_refin, have_refout, have_xorout;
    bool have_check, have_residue;
    unsigned int width;
    reg_t poly, init, xorout, check, residue;
    bool refin, refout;
    bool have_augmented_init;
    reg_t augmented_init;
    enum algo algo;
    unsigned int interleave;
    const char *name, *crc_type, *table_type, *output;
    bool rust, test, list_models, self_check;
};

static reg_t parse_hex(const char *option, const char *value)
{
    const char *p = value;
    reg_t result = 0;
    int digits = 0;

    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2;
    }
    for (; *p; p++) {
        int d;
        if (*p >= '0' && *p <= '9') {
            d = *p - '0';
        } else if (*p >= 'a' && *p <= 'f') {
            d = *p - 'a' + 10;
        } else if (*p >= 'A' && *p <= 'F') {
            d = *p - 'A' + 10;
        } else {
            usage_error("invalid hexadecimal value for %s: '%s'", option, value);
            return 0;
        }
        if (result >> 60) {
            usage_error("value for %s is larger than 64 bits: '%s'", option, value);
        }
        result = result << 4 | (reg_t)d;
        digits++;
    }
    if (digits == 0) {
        usage_error("missing hexadecimal value for %s", option);
    }
    return result;
}

static unsigned int parse_number(const char *option, const char *value, unsigned int min,
                                 unsigned int max)
{
    char *end;
    unsigned long n;

    errno = 0;
    n = strtoul(value, &end, 10);
    if (!isdigit((unsigned char)value[0]) || *end || errno || n < min || n > max) {
        usage_error("%s must be a number from %u to %u: '%s'", option, min, max, value);
    }
    return (unsigned int)n;
}

static bool parse_bool(const char *option, const char *value)
{
    if (!strcmp(value, "true") || !strcmp(value, "1") || !strcmp(value, "yes")) {
        return true;
    }
    if (!strcmp(value, "false") || !strcmp(value, "0") || !strcmp(value, "no")) {
        return false;
    }
    usage_error("%s must be true or false: '%s'", option, value);
    return false;
}

/* A C identifier that starts with a letter, so its upper case is not reserved */
static bool valid_identifier(const char *s)
{
    if (!isalpha((unsigned char)*s)) {
        return false;
    }
    for (; *s; s++) {
        if (!isalnum((unsigned char)*s) && *s != '_') {
            return false;
        }
    }
    return true;
}

/*
 * The bits a standard unsigned integer type has at least, 0 for a standard
 * signed type, or -1 for a type that is not known, such as a typedef
 */
static int type_bits(const char *type)
{
    static const struct {
        const char *name;
        int bits;
    } types[] = {
        { "unsigned char", 8 }, { "unsigned short", 16 }, { "unsigned short int", 16 },
        { "unsigned", 16 }, { "unsigned int", 16 }, { "unsigned long", 32 },
        { "unsigned long int", 32 }, { "unsigned long long", 64 },
        { "unsigned long long int", 64 }, { "uintmax_t", 64 },
        { "char", 0 }, { "signed char", 0 }, { "short", 0 }, { "short int", 0 },
        { "signed short", 0 }, { "signed short int", 0 }, { "int", 0 }, { "signed", 0 },
        { "signed int", 0 }, { "long", 0 }, { "long int", 0 }, { "signed long", 0 },
        { "signed long int", 0 }, { "long long", 0 }, { "long long int", 0 },
        { "signed long long", 0 }, { "signed long long int", 0 }, { "intmax_t", 0 },
    };
    /* <stdint.h> types: [u]intN_t, [u]int_leastN_t and [u]int_fastN_t */
    static const char *prefixes[] = {
        "uint_least", "uint_fast", "uint", "int_least", "int_fast", "int"
    };
    size_t i;

    for (i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
        if (!strcmp(type, types[i].name)) {
            return types[i].bits;
        }
    }
    for (i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t len = strlen(prefixes[i]);

        if (!strncmp(type, prefixes[i], len)) {
            const char *n = type + len;
            int bits = !strcmp(n, "8_t") ? 8 : !strcmp(n, "16_t") ? 16 :
                       !strcmp(n, "32_t") ? 32 : !strcmp(n, "64_t") ? 64 : -1;

            if (bits > 0) {
                return type[0] == 'u' ? bits : 0;
            }
        }
    }
    return -1;
}

/* Refuses a --crc-type or --table-type that cannot hold the register */
static void check_type(const char *option, const char *type, unsigned int bits)
{
    int b = type ? type_bits(type) : -1;

    if (b == 0) {
        usage_error("%s must be an unsigned type: '%s'", option, type);
    }
    if (b > 0 && (unsigned int)b < bits) {
        usage_error("%s=%s is too narrow: this CRC needs a type of at least %u bits",
                    option, type, bits);
    }
}

/* A C type name: identifiers separated by single spaces, such as "unsigned long" */
static bool valid_type(const char *s)
{
    bool start = true;

    for (; *s; s++) {
        if (*s == ' ' && !start && s[1] && s[1] != ' ') {
            start = true;
        } else if (isalpha((unsigned char)*s) || *s == '_' ||
                   (!start && isdigit((unsigned char)*s))) {
            start = false;
        } else {
            return false;
        }
    }
    return !start;
}

static void set_option(struct options *o, enum opt_id id, const char *option, const char *value)
{
    size_t i;

    switch (id) {
    case OPT_MODEL:
        o->model = value;
        break;
    case OPT_WIDTH:
        o->width = parse_number(option, value, 1, 64);
        o->have_width = true;
        break;
    case OPT_POLY:
        o->poly = parse_hex(option, value);
        o->have_poly = true;
        break;
    case OPT_INIT:
        o->init = parse_hex(option, value);
        o->have_init = true;
        break;
    case OPT_REFIN:
        o->refin = value ? parse_bool(option, value) : true;
        o->have_refin = true;
        break;
    case OPT_REFOUT:
        o->refout = value ? parse_bool(option, value) : true;
        o->have_refout = true;
        break;
    case OPT_XOROUT:
        o->xorout = parse_hex(option, value);
        o->have_xorout = true;
        break;
    case OPT_CHECK:
        o->check = parse_hex(option, value);
        o->have_check = true;
        break;
    case OPT_RESIDUE:
        o->residue = parse_hex(option, value);
        o->have_residue = true;
        break;
    case OPT_MODEL_NAME:
        break;
    case OPT_AUGMENTED_INIT:
        o->augmented_init = parse_hex(option, value);
        o->have_augmented_init = true;
        break;
    case OPT_LANGUAGE:
        if (strcmp(value, "rust") && strcmp(value, "c") && strcmp(value, "c99")) {
            usage_error("--language must be c, c99 or rust");
        }
        o->rust = !strcmp(value, "rust");
        break;
    case OPT_ALGORITHM:
        for (i = 0; i < ALGORITHM_COUNT; i++) {
            if (!strcmp(value, algorithms[i].name)) {
                o->algo = algorithms[i].algo;
                return;
            }
        }
        usage_error("unknown algorithm '%s'", value);
        break;
    case OPT_INTERLEAVE:
        o->interleave = parse_number(option, value, 1, 8);
        break;
    case OPT_NAME:
        if (!valid_identifier(value) || strlen(value) > 40) {
            usage_error("--name must start with a letter and contain at most 40 characters "
                        "(letters, digits or underscores): '%s'", value);
        }
        o->name = value;
        break;
    case OPT_CRC_TYPE:
    case OPT_TABLE_TYPE:
        if (!valid_type(value) || strlen(value) > 40) {
            usage_error("invalid C type for %s: '%s'", option, value);
        }
        if (id == OPT_CRC_TYPE) {
            o->crc_type = value;
        } else {
            o->table_type = value;
        }
        break;
    case OPT_OUTPUT:
        o->output = value;
        break;
    case OPT_TEST:
        o->test = true;
        break;
    case OPT_LIST_MODELS:
        o->list_models = true;
        break;
    case OPT_SELF_CHECK:
        o->self_check = true;
        break;
    case OPT_HELP:
        help();
        exit(0);
    case OPT_VERSION:
        version();
        exit(0);
    }
}

static void parse_args(struct options *o, int argc, char *argv[])
{
    /* An option such as --refin given without its optional value */
    const char *bare_option = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        const struct option_def *def = NULL;
        const char *value = NULL;
        char option[48];
        size_t k;

        if (arg[0] == '-' && arg[1] == '-') {
            const char *eq = strchr(arg + 2, '=');
            size_t len = eq ? (size_t)(eq - arg - 2) : strlen(arg + 2);

            for (k = 0; k < OPTION_COUNT; k++) {
                if (strlen(option_defs[k].name) == len &&
                    !strncmp(option_defs[k].name, arg + 2, len)) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "--%s", def->name);
            if (eq) {
                if (def->arg == ARG_NONE) {
                    usage_error("%s does not take a value", option);
                }
                value = eq + 1;
            } else if (def->arg == ARG_REQUIRED) {
                if (i + 1 >= argc) {
                    usage_error("%s needs a value", option);
                }
                value = argv[++i];
            }
        } else if (arg[0] == '-' && arg[1]) {
            for (k = 0; k < OPTION_COUNT; k++) {
                if (option_defs[k].short_name == arg[1]) {
                    def = &option_defs[k];
                }
            }
            if (!def) {
                usage_error("unknown option '%s'", arg);
                return;
            }
            snprintf(option, sizeof(option), "-%c", def->short_name);
            if (def->arg == ARG_REQUIRED) {
                if (arg[2]) {
                    value = arg + 2;
                } else if (i + 1 < argc) {
                    value = argv[++i];
                } else {
                    usage_error("%s needs a value", option);
                }
            } else if (arg[2]) {
                usage_error("unknown option '%s'", arg);
            }
        } else {
            const char *eq = strchr(arg, '=');
            size_t len = eq ? (size_t)(eq - arg) : 0;

            for (k = 0; eq && k < KEY_COUNT; k++) {
                if (strlen(key_defs[k].key) == len && !strncmp(key_defs[k].key, arg, len)) {
                    snprintf(option, sizeof(option), "%s=", key_defs[k].key);
                    set_option(o, key_defs[k].id, option, eq + 1);
                    break;
                }
            }
            if (!eq && bare_option) {
                usage_error("unexpected argument '%s'; to give --%s a value, write --%s=%s",
                            arg, bare_option, bare_option, arg);
            }
            if (!eq || k == KEY_COUNT) {
                usage_error("unexpected argument '%s'", arg);
            }
            bare_option = NULL;
            continue;
        }
        set_option(o, def->id, option, value);
        bare_option = def->arg == ARG_OPTIONAL && !value ? def->name : NULL;
    }
}

/* Build the model from the options and check it */
static struct model make_model(const struct options *o)
{
    struct model m = { 0, 0, 0, false, false, 0 };
    reg_t mask;

    if (o->model) {
        const struct catalogue_entry *e = find_model(o->model);
        if (!e) {
            usage_error("unknown model '%s'; see --list-models", o->model);
            return m;
        }
        m = entry_model(e);
    }
    if (o->have_width) m.width = o->width;
    if (o->have_poly) m.poly = o->poly;
    if (o->have_init && o->have_augmented_init) {
        usage_error("give either --init or --augmented-init, not both");
    }
    if (o->have_init) m.init = o->init;
    if (o->have_augmented_init) m.init = o->augmented_init;
    if (o->have_refin) m.refin = o->refin;
    if (o->have_refout) m.refout = o->refout;
    if (o->have_xorout) m.xorout = o->xorout;

    if (!m.width || (!o->model && !o->have_poly)) {
        usage_error("--width and --poly are required, unless --model is given");
    }
    mask = width_mask(m.width);
    if (m.poly & ~mask) {
        usage_error("poly 0x%" PRIx64 " has more than %u bits", m.poly, m.width);
    }
    if (m.init & ~mask) {
        usage_error("init 0x%" PRIx64 " has more than %u bits", m.init, m.width);
    }
    if (m.xorout & ~mask) {
        usage_error("xorout 0x%" PRIx64 " has more than %u bits", m.xorout, m.width);
    }

    if (o->have_augmented_init) {
        /*
         * The augmented algorithm shifts the message through the register and
         * appends width zero bits. Its initial register, shifted by width zero
         * bits, is the initial register of the direct algorithm.
         */
        m.init = feed_bits(&m, m.init, 0, m.width);
    }

    if (o->have_check && crc_check(&m) != o->check) {
        fail("check=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->check, crc_check(&m));
    }
    if (o->have_residue && crc_residue(&m) != o->residue) {
        fail("residue=0x%" PRIx64 " was given, but these parameters give 0x%" PRIx64,
             o->residue, crc_residue(&m));
    }
    return m;
}

/* Canonical command line for the header comment, wrapped to fit it */
static const char *make_command(const struct gen *g, const struct options *o)
{
    const struct model *m = &g->m;
    unsigned int digits = (m->width + 3) / 4;
    const char *words[14];
    const char *command = "universal_crc";
    size_t count = 0, i, line = strlen(command);

    if (g->rust) words[count++] = "--language=rust";
    words[count++] = str("--width=%u", m->width);
    words[count++] = str("--poly=%s", hex(m->poly, digits));
    words[count++] = str("--init=%s", hex(m->init, digits));
    words[count++] = str("--refin=%s", m->refin ? "true" : "false");
    words[count++] = str("--refout=%s", m->refout ? "true" : "false");
    words[count++] = str("--xorout=%s", hex(m->xorout, digits));
    for (i = 0; i < ALGORITHM_COUNT; i++) {
        if (algorithms[i].algo == g->algo) {
            words[count++] = str("--algorithm=%s", algorithms[i].name);
            if (g->algo == ALGO_INTERLEAVED || g->algo == ALGO_CLMUL) {
                words[count++] = str("--interleave=%u", g->interleave);
            }
        }
    }
    if (strcmp(g->name, "crc")) {
        words[count++] = str("--name=%s", g->name);
    }
    if (o->crc_type) {
        words[count++] = str("--crc-type='%s'", o->crc_type);
    }
    if (o->table_type) {
        words[count++] = str("--table-type='%s'", o->table_type);
    }
    if (g->test) {
        words[count++] = "--test";
    }

    for (i = 0; i < count; i++) {
        size_t len = strlen(words[i]);

        if (line + 1 + len > 70) {
            command = str("%s \\\n *     %s", command, words[i]);
            line = 4 + len;
        } else {
            command = str("%s %s", command, words[i]);
            line += 1 + len;
        }
    }
    return command;
}

static FILE *open_output(const char *dir, const char *name, const char *suffix)
{
    const char *path = str("%s/%s%s", dir, name, suffix);
    FILE *f = fopen(path, "w");
    if (!f) {
        fail("cannot write %s: %s", path, strerror(errno));
    }
    return f;
}

static void close_output(FILE *f)
{
    check_output_complete();
    if (fflush(f) || ferror(f) || (f != stdout && fclose(f))) {
        fail("write error: %s", strerror(errno));
    }
}

int main(int argc, char *argv[])
{
    struct options o;
    struct gen g;
    size_t i;

    memset(&o, 0, sizeof(o));
    o.algo = ALGO_BYTE;
    o.name = "crc";
    parse_args(&o, argc, argv);

    if (o.list_models) {
        list_models();
        return 0;
    }
    if (o.self_check) {
        return self_check();
    }

    memset(&g, 0, sizeof(g));
    current = &g;
    g.m = make_model(&o);
    g.algo = o.algo;
    if (o.interleave && g.algo != ALGO_INTERLEAVED && g.algo != ALGO_CLMUL) {
        usage_error("--interleave is only for the interleaved and clmul algorithms");
    }
    g.interleave = o.interleave ? o.interleave : DEFAULT_INTERLEAVE;
    g.name = o.name;
    for (i = 0; g.name[i]; i++) {
        g.upper[i] = (char)toupper((unsigned char)g.name[i]);
    }
    snprintf(g.table, sizeof(g.table), "%s_table", g.name);
    g.tbits = g.m.width <= 8 ? 8 : g.m.width <= 16 ? 16 : g.m.width <= 32 ? 32 : 64;
    g.shift = g.tbits - g.m.width;
    g.tmask = width_mask(g.tbits);
    g.rust = o.rust;
    if (o.rust && (o.crc_type || o.table_type)) {
        usage_error("--crc-type and --table-type are only for C");
    }
    g.crc_type = o.rust ? str("u%u", g.tbits) : o.crc_type;
    g.custom_type = o.crc_type != NULL;
    g.custom_table = o.table_type != NULL;
    if (!g.crc_type) {
        static const char *types[] = { "uint8_t", "uint16_t", "uint32_t", "uint64_t" };
        g.crc_type = types[g.tbits == 8 ? 0 : g.tbits == 16 ? 1 : g.tbits == 32 ? 2 : 3];
    }
    g.tab_type = o.table_type ? o.table_type : g.crc_type;
    check_type("--crc-type", o.crc_type, g.tbits);
    check_type("--table-type", o.table_type, g.tbits);
    g.narrow = g.tbits < 32 || o.crc_type || o.table_type;
    g.test = o.test;
    g.stdout_mode = o.output == NULL;
    g.command = make_command(&g, &o);

    if (g.rust) {
        out = g.stdout_mode ? stdout : open_output(o.output, g.name, ".rs");
        emit_rust(&g);
        close_output(out);
    } else if (g.stdout_mode) {
        out = stdout;
        emit_header(&g);
        emit("\n");
        emit_source(&g);
        if (g.test) {
            emit("\n");
            emit_test(&g);
        }
        close_output(out);
    } else {
        out = open_output(o.output, g.name, ".h");
        emit_header(&g);
        close_output(out);
        out = open_output(o.output, g.name, ".c");
        emit_source(&g);
        close_output(out);
        if (g.test) {
            out = open_output(o.output, g.name, "_test.c");
            emit_test(&g);
            close_output(out);
        }
    }
    free_strings();
    free(out_line);
    return 0;
}
