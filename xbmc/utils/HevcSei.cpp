/*
 *  Copyright (C) 2024 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "HevcSei.h"

#include "utils/BitReader.h"

#include <utility>

void HevcAddStartCodeEmulationPrevention3Byte(std::vector<uint8_t>& buf)
{
  size_t preventionBytes = 0;
  for (size_t pos = 3; pos < buf.size(); ++pos)
  {
    if (buf[pos - 2] == 0 && buf[pos - 1] == 0 && buf[pos] <= 3)
    {
      ++preventionBytes;
      ++pos;
    }
  }
  if (preventionBytes == 0)
    return;

  buf.insert(buf.begin(), preventionBytes, 0);
  size_t written = 0;
  for (size_t read = preventionBytes; read < buf.size(); ++read)
  {
    const uint8_t byte = buf[read];
    if (written > 2 && buf[written - 2] == 0 && buf[written - 1] == 0 && byte <= 3)
      buf[written++] = 3;
    buf[written++] = byte;
  }
}

void HevcClearStartCodeEmulationPrevention3Byte(const uint8_t* buf,
                                                const size_t len,
                                                std::vector<uint8_t>& out)
{
  out.clear();
  size_t i = 0;

  if (len > 2)
  {
    out.reserve(len);

    out.emplace_back(buf[0]);
    out.emplace_back(buf[1]);

    for (i = 2; i < len; i++)
    {
      if (!(buf[i - 2] == 0 && buf[i - 1] == 0 && buf[i] == 3))
        out.emplace_back(buf[i]);
    }
  }
  else
  {
    out.assign(buf, buf + len);
  }
}

int CHevcSei::ParseSeiMessage(CBitReader& br, std::vector<CHevcSei>& messages)
{
  CHevcSei sei;
  uint8_t lastPayloadTypeByte{0};
  uint8_t lastPayloadSizeByte{0};

  sei.m_msgOffset = br.Position() / 8;

  lastPayloadTypeByte = br.ReadBits(8);
  while (lastPayloadTypeByte == 0xFF)
  {
    lastPayloadTypeByte = br.ReadBits(8);
    sei.m_payloadType += 255;
  }

  sei.m_payloadType += lastPayloadTypeByte;

  lastPayloadSizeByte = br.ReadBits(8);
  while (lastPayloadSizeByte == 0xFF)
  {
    lastPayloadSizeByte = br.ReadBits(8);
    sei.m_payloadSize += 255;
  }

  sei.m_payloadSize += lastPayloadSizeByte;
  sei.m_payloadOffset = br.Position() / 8;

  // Invalid size
  if (br.Error() || sei.m_payloadSize > br.BitsLeft() / 8)
    return 1;

  br.SkipBits(sei.m_payloadSize * 8);
  messages.emplace_back(sei);

  return 0;
}

void CHevcSei::ParseSeiRbspInternal(const uint8_t* buf, size_t len, std::vector<CHevcSei>& messages)
{
  messages.clear();

  if (len > 4)
  {
    CBitReader br({buf, len});

    // forbidden_zero_bit, nal_type, nuh_layer_id, temporal_id
    // nal_type == SEI_PREFIX should already be verified by caller
    br.SkipBits(16);

    while (true)
    {
      if (ParseSeiMessage(br, messages))
        break;

      if (br.BitsLeft() <= 8)
        break;
    }
  }
}

std::vector<CHevcSei> CHevcSei::ParseSeiRbsp(const uint8_t* buf, const size_t len)
{
  std::vector<CHevcSei> messages;
  ParseSeiRbspInternal(buf, len, messages);
  return messages;
}

std::vector<CHevcSei> CHevcSei::ParseSeiRbspUnclearedEmulation(const uint8_t* inData,
                                                               const size_t inDataLen,
                                                               std::vector<uint8_t>& buf)
{
  HevcClearStartCodeEmulationPrevention3Byte(inData, inDataLen, buf);
  return ParseSeiRbsp(buf.data(), buf.size());
}

std::optional<const CHevcSei*> CHevcSei::FindHdr10PlusSeiMessage(
    const std::vector<uint8_t>& buf, const std::vector<CHevcSei>& messages)
{
  for (const CHevcSei& sei : messages)
  {
    // User Data Registered ITU-T T.35
    if (sei.m_payloadType == 4 && sei.m_payloadSize >= 7)
    {
      CBitReader br({buf.data() + sei.m_payloadOffset, sei.m_payloadSize});
      const auto itu_t_t35_country_code = br.ReadBits(8);
      const auto itu_t_t35_terminal_provider_code = br.ReadBits(16);
      const auto itu_t_t35_terminal_provider_oriented_code = br.ReadBits(16);

      // United States, Samsung Electronics America, ST 2094-40
      if (itu_t_t35_country_code == 0xB5 && itu_t_t35_terminal_provider_code == 0x003C &&
          itu_t_t35_terminal_provider_oriented_code == 0x0001)
      {
        const auto application_identifier = br.ReadBits(8);
        const auto application_version = br.ReadBits(8);

        if (application_identifier == 4 && application_version <= 1)
          return &sei;
      }
    }
  }

  return {};
}

std::pair<bool, std::vector<uint8_t>> CHevcSei::RemoveHdr10PlusFromSeiNalu(const uint8_t* inData,
                                                                           const size_t inDataLen)
{
  std::vector<uint8_t> buf;
  std::vector<CHevcSei> messages;
  const bool containsHdr10Plus = RemoveHdr10PlusFromSeiNalu(inData, inDataLen, buf, messages);
  return {containsHdr10Plus, std::move(buf)};
}

bool CHevcSei::RemoveHdr10PlusFromSeiNalu(const uint8_t* inData,
                                          size_t inDataLen,
                                          std::vector<uint8_t>& buf,
                                          std::vector<CHevcSei>& messages)
{
  HevcClearStartCodeEmulationPrevention3Byte(inData, inDataLen, buf);
  ParseSeiRbspInternal(buf.data(), buf.size(), messages);

  if (auto res = CHevcSei::FindHdr10PlusSeiMessage(buf, messages))
  {
    auto msg = *res;

    if (messages.size() > 1)
    {
      // Multiple SEI messages in NALU, remove only the HDR10+ one
      buf.erase(std::next(buf.begin(), msg->m_msgOffset),
                std::next(buf.begin(), msg->m_payloadOffset + msg->m_payloadSize));
      HevcAddStartCodeEmulationPrevention3Byte(buf);
    }
    else
    {
      // Single SEI message in NALU
      buf.clear();
    }
    return true;
  }

  // No HDR10+
  buf.clear();
  return false;
}
