//============================================================================
//
//   SSSS    tt          lll  lll
//  SS  SS   tt           ll   ll
//  SS     tttttt  eeee   ll   ll   aaaa
//   SSSS    tt   ee  ee  ll   ll      aa
//      SS   tt   eeeeee  ll   ll   aaaaa  --  "An Atari 2600 VCS Emulator"
//  SS  SS   tt   ee      ll   ll  aa  aa
//   SSSS     ttt  eeeee llll llll  aaaaa
//
// Copyright (c) 1995-2026 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#ifndef AUDIO_SETTINGS_HXX
#define AUDIO_SETTINGS_HXX

#include "bspf.hxx"

class Settings;

class AudioSettings
{
  public:

    enum class Preset: uInt8 {
      custom                 = 0,
      lowQualityMediumLag    = 1,
      highQualityMediumLag   = 2,
      highQualityLowLag      = 3,
      ultraQualityMinimalLag = 4
    };

    enum class ResamplingQuality: uInt8 {
      nearestNeighbour   = 0,
      lanczos_2          = 1,
      lanczos_3          = 2
    };

    static constexpr string_view SETTING_PRESET              = "audio.preset";
    static constexpr string_view SETTING_SAMPLE_RATE         = "audio.sample_rate";
    static constexpr string_view SETTING_BUFFER_SIZE         = "audio.buffer_size";
    static constexpr string_view SETTING_HEADROOM            = "audio.headroom";
    static constexpr string_view SETTING_RESAMPLING_QUALITY  = "audio.resampling_quality";
    static constexpr string_view SETTING_STEREO              = "audio.stereo";
    static constexpr string_view SETTING_LOW_PASS            = "audio.low_pass";
    static constexpr string_view SETTING_VOLUME              = "audio.volume";
    static constexpr string_view SETTING_TIA_VOLUME          = "audio.tia_volume";
    static constexpr string_view SETTING_ENABLED             = "audio.enabled";
    static constexpr string_view SETTING_DPC_PITCH           = "audio.dpc_pitch";

    static constexpr Preset DEFAULT_PRESET                          = Preset::highQualityMediumLag;
    static constexpr uInt32 DEFAULT_SAMPLE_RATE                     = 44100;
    static constexpr uInt32 DEFAULT_FRAGMENT_SIZE                   = 512;
    static constexpr uInt32 DEFAULT_BUFFER_SIZE                     = 3;
    static constexpr uInt32 DEFAULT_HEADROOM                        = 2;
    static constexpr ResamplingQuality DEFAULT_RESAMPLING_QUALITY   = ResamplingQuality::lanczos_2;
    static constexpr bool DEFAULT_STEREO                            = false;
    static constexpr bool DEFAULT_LOW_PASS                          = false;
    static constexpr uInt32 DEFAULT_VOLUME                          = 80;
    static constexpr uInt32 DEFAULT_TIA_VOLUME                      = 100;
    static constexpr bool DEFAULT_ENABLED                           = true;
    static constexpr uInt32 DEFAULT_DPC_PITCH                       = 20000;

    static constexpr int MAX_BUFFER_SIZE = 10;
    static constexpr int MAX_HEADROOM    = 10;

    static constexpr uInt32 MIN_DPC_PITCH = 10000;

  public:

    explicit AudioSettings(Settings& mySettings);

    static void normalize(Settings& settings);

    Preset preset();

    uInt32 sampleRate();

    uInt32 fragmentSize();

    uInt32 bufferSize();

    uInt32 headroom();

    ResamplingQuality resamplingQuality();

    bool stereo() const;

    bool lowPass() const;

    uInt32 volume() const;

    uInt32 tiaVolume() const;

    bool enabled() const;

    uInt32 dpcPitch() const;

    void setPreset(Preset preset);

    void setSampleRate(uInt32 sampleRate);

    void setFragmentSize(uInt32 fragmentSize);

    void setBufferSize(uInt32 bufferSize);

    void setHeadroom(uInt32 headroom);

    void setResamplingQuality(ResamplingQuality resamplingQuality);

    void setStereo(bool allROMs);

    void setLowPass(bool enable);

    void setDpcPitch(uInt32 pitch);

    void setVolume(uInt32 volume);

    void setTiaVolume(uInt32 volume);

    void setEnabled(bool isEnabled);

    void setPersistent(bool isPersistent);

  private:

    bool customSettings() const;

    void updatePresetFromSettings();

  private:

    Settings& mySettings;

    Preset myPreset{Preset::custom};

    uInt32 myPresetSampleRate{0};
    uInt32 myPresetFragmentSize{1024}; // no longer configurable in sound backend

    uInt32 myPresetBufferSize{0};
    uInt32 myPresetHeadroom{0};
    ResamplingQuality myPresetResamplingQuality{ResamplingQuality::nearestNeighbour};

    bool myIsPersistent{true};
};

#endif  // AUDIO_SETTINGS_HXX
