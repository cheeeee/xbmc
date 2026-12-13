/*
 *  Copyright (C) 2010-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/AudioEngine/Interfaces/AESink.h"
#include "cores/AudioEngine/Utils/AEDeviceInfo.h"

#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <stdint.h>
#include <vector>

#include <x3daudio.h>
#include <xapofx.h>
#include <xaudio2.h>
#include <xaudio2fx.h>

class CAESinkXAudio : public IAESink
{
public:
    virtual const char *GetName() { return "XAudio"; }

    CAESinkXAudio();
    virtual ~CAESinkXAudio();

    static void Register();
    static std::unique_ptr<IAESink> Create(std::string& device, AEAudioFormat& desiredFormat);

    bool Initialize (AEAudioFormat &format, std::string &device) override;
    void Deinitialize() override;

    void GetDelay(AEDelayStatus& status) override;
    double GetCacheTotal() override;
    double GetLatency() override;
    unsigned int AddPackets(uint8_t **data, unsigned int frames, unsigned int offset) override;
    void Drain() override;

    static void EnumerateDevicesEx(AEDeviceInfoList &deviceInfoList, bool force = false);

private:
    struct PacketBuffer
    {
      std::vector<uint8_t> data;
      uint32_t frames{0};
    };

    struct VoiceCallback : public IXAudio2VoiceCallback
    {
      explicit VoiceCallback(CAESinkXAudio& sink) : m_sink(sink)
      {
        mBufferEnd.reset(CreateEventEx(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE));
        if (!mBufferEnd)
        {
          throw std::exception("CreateEventEx BufferEnd");
        }
        if (NULL == (m_StreamEndEvent = CreateEventEx(nullptr, nullptr, CREATE_EVENT_MANUAL_RESET,
                                                      EVENT_MODIFY_STATE | SYNCHRONIZE)))
        {
          throw std::exception("CreateEventEx StreamEnd");
        }
      }
      virtual ~VoiceCallback()
      {
        if (m_StreamEndEvent != NULL)
          CloseHandle(m_StreamEndEvent);
      }

      STDMETHOD_(void, OnVoiceProcessingPassStart) (UINT32) override {}
      STDMETHOD_(void, OnVoiceProcessingPassEnd)() override {}
      STDMETHOD_(void, OnStreamEnd)() override
      {
        if (m_StreamEndEvent != NULL)
          SetEvent(m_StreamEndEvent);
      }
      STDMETHOD_(void, OnBufferStart)(void*) override {}
      STDMETHOD_(void, OnBufferEnd)(void* context) override
      {
        // Counters must be updated before the event wakes up AddPackets()
        const auto* packet = static_cast<const PacketBuffer*>(context);
        m_sink.m_framesInBuffers -= packet->frames;
        --m_sink.m_buffersInFlight;
        SetEvent(mBufferEnd.get());
      }

      STDMETHOD_(void, OnLoopEnd)(void*) override {}
      STDMETHOD_(void, OnVoiceError)(void*, HRESULT) override {}

      struct handle_closer
      {
        void operator()(HANDLE h) const
        {
          assert(h != INVALID_HANDLE_VALUE);
          if (h)
            CloseHandle(h);
        }
      };
      CAESinkXAudio& m_sink;
      std::unique_ptr<void, handle_closer> mBufferEnd;
      HANDLE m_StreamEndEvent{0};
    };

    bool InitializeInternal(std::string deviceId, AEAudioFormat& format);

    /*!
     * \brief Add a 1 frame long buffer with the end of stream flag to the voice.
     * \return true for success, false for failure
     */
    bool AddEndOfStreamPacket();
    /*!
     * \brief Create a XAUDIO2_BUFFER backed by the next free PacketBuffer of the pool, which
     * must have been made available by WaitForPacketBuffer().
     * \param data data of the frames to copy. if null, the new buffer will contain silence.
     * \param frames number of frames, at most the sink format frames
     * \param offset offset from the start in the data buffer.
     * \return the new buffer
     */
    XAUDIO2_BUFFER BuildXAudio2Buffer(uint8_t** data, unsigned int frames, unsigned int offset);
    /*!
     * \brief Submit a buffer made by BuildXAudio2Buffer() to the voice and account for it.
     * \return the result of SubmitSourceBuffer. On failure nothing is accounted.
     */
    HRESULT SubmitPacketBuffer(const XAUDIO2_BUFFER& xbuffer, unsigned int frames);
    /*!
     * \brief Wait until a PacketBuffer is free and at most maxFramesQueued frames are queued.
     * \return false on timeout
     */
    bool WaitForPacketBuffer(unsigned int maxFramesQueued = UINT_MAX);
    /*!
     * \brief Wait until XAudio2 has released all queued PacketBuffers.
     * \return false on timeout
     */
    bool WaitForBuffersReleased(std::chrono::milliseconds timeout);

    Microsoft::WRL::ComPtr<IXAudio2> m_xAudio2;
    IXAudio2MasteringVoice* m_masterVoice{nullptr};
    IXAudio2SourceVoice* m_sourceVoice{nullptr};
    VoiceCallback m_voiceCallback{*this};

    AEAudioFormat m_format;

    uint64_t m_sinkFrames{0};
    std::atomic<uint16_t> m_framesInBuffers{0};

    // Packet buffers are submitted and released by XAudio2 in FIFO order
    static constexpr size_t PACKET_BUFFER_COUNT{16};
    std::array<PacketBuffer, PACKET_BUFFER_COUNT> m_packetBuffers;
    size_t m_packetHead{0}; // next buffer to submit, only used by the sink thread
    std::atomic<size_t> m_buffersInFlight{0};

    // time between next buffer of data from SoftAE and driver call for data
    double m_avgTimeWaiting{50.0};

    bool m_running{false};
    bool m_initialized{false};
    bool m_isSuspended{false}; // sink is in a suspended state - release audio device
    bool m_isDirty{false}; // sink output failed - needs re-init or new device

    LARGE_INTEGER m_timerFreq{}; // performance counter frequency for latency calculations
};
