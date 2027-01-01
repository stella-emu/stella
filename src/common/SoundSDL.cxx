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
// Copyright (c) 1995-2027 by Bradford W. Mott, Stephen Anthony
// and the Stella Team
//
// See the file "License.txt" for information on usage and redistribution of
// this file, and for a DISCLAIMER OF ALL WARRANTIES.
//============================================================================

#ifdef SOUND_SUPPORT

#include <cmath>
#include <iomanip>

#include "SDL_lib.hxx"
#include "FSNode.hxx"
#include "Logger.hxx"
#include "FrameBuffer.hxx"
#include "OSystem.hxx"
#include "Console.hxx"
#include "AudioQueue.hxx"
#include "EmulationTiming.hxx"
#include "AudioSettings.hxx"
#include "audio/SimpleResampler.hxx"
#include "audio/LanczosResampler.hxx"
#include "ThreadDebugging.hxx"

#include "SoundSDL.hxx"

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SoundSDL::SoundSDL(OSystem& osystem, AudioSettings& audioSettings)
  : Sound{osystem},
    myAudioSettings{audioSettings}
{
  ASSERT_MAIN_THREAD;

  Logger::debug("SoundSDL::SoundSDL started ...");

  if(!SDL_InitSubSystem(SDL_INIT_AUDIO))
  {
    Logger::error(std::format("WARNING: Failed to initialize SDL audio system! \n"
      "         {}\n", SDL_GetError()));
    return;
  }

  SDL_zero(mySpec);
  if(!myAudioSettings.enabled())
    Logger::info("Sound disabled\n");

  Logger::debug("SoundSDL::SoundSDL initialized");

  // Reserve 8K for the audio buffer; seems to be enough on most systems
  myBuffer.resize(8_KB);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SoundSDL::~SoundSDL()
{
  ASSERT_MAIN_THREAD;

  // The WAV stream must go before the audio subsystem is shut down below
  myWavHandler.close();

  if(!myIsInitializedFlag)
    return;

  if(mySpeechStream)
    SDL_DestroyAudioStream(mySpeechStream);
  SDL_DestroyAudioStream(myStream);
  SDL_CloseAudioDevice(myDevice);
  SDL_QuitSubSystem(SDL_INIT_AUDIO);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SoundSDL::openDevice()
{
  ASSERT_MAIN_THREAD;

  const auto SOUND_ERROR = [this] -> bool
  {
    Logger::error(std::format("WARNING: Couldn't open SDL audio device! \n"
      "         {}\n", SDL_GetError()));
    return myIsInitializedFlag = false;
  };

  if(myIsInitializedFlag)
  {
    SDL_DestroyAudioStream(myStream);
    myStream = nullptr;
    // This also unbinds the WAV stream, which is rebound below
    SDL_CloseAudioDevice(myDevice);
  }

  // Speech is bound to the device being replaced, where it would never drain;
  // queueSpeech() starts a new stream on the new device
  if(mySpeechStream)
  {
    SDL_DestroyAudioStream(mySpeechStream);
    mySpeechStream = nullptr;
    mySpeechRate = 0;
  }

  mySpec = { SDL_AUDIO_F32, 2, I32(myAudioSettings.sampleRate()) };

  myDevice = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &mySpec);
  if(myDevice == 0)
    return SOUND_ERROR();
  myStream = SDL_CreateAudioStream(&mySpec, nullptr);
  if(!myStream)
    return SOUND_ERROR();
  if(!SDL_BindAudioStream(myDevice, myStream))
    return SOUND_ERROR();
  if(!SDL_SetAudioStreamGetCallback(myStream, audioCallback, this))
    return SOUND_ERROR();
  myWavHandler.rebind(myDevice);

  return myIsInitializedFlag = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::setEnabled(bool enable)
{
  // Muting and pausing belong to the current mode, and are not changed here
  setVolume(enable ? myAudioSettings.volume() : 0, false);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::open(shared_ptr<AudioQueue> audioQueue,
                    shared_ptr<const EmulationTiming> emulationTiming)
{
  if(!myAudioSettings.enabled())
  {
    Logger::info("Sound disabled\n");
    return;
  }
  // The current mode decides whether sound is paused, so keep it that way
  const bool wasPaused = pause(true);

  const string pre_about = myAboutString;

  myAudioQueue = std::move(audioQueue);
  myEmulationTiming = std::move(emulationTiming);
  myUnderrun = true;
  myCurrentFragment = nullptr;

  myAudioQueue->ignoreOverflows(!myAudioSettings.enabled());
  myWavHandler.setSpeed(262 * 60 * 2. / myEmulationTiming->audioSampleRate());

  // Do we need to re-open the sound device?
  // Only do this when absolutely necessary
  if(myAudioSettings.sampleRate() != U32(mySpec.freq))
    openDevice();

  Logger::debug("SoundSDL::open started ...");

  // Adjust volume to that defined in settings
  setVolume(myAudioSettings.volume());

  // Initialize resampler; must be done after the sound device has opened
  initResampler();

  // Show some info
  myAboutString = about();
  if(myAboutString != pre_about)
    Logger::info(myAboutString);

  // And start the SDL sound subsystem, unless it was paused ...
  pause(wasPaused);

  Logger::debug("SoundSDL::open finished");
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::mute(bool enable)
{
  myMuted = enable;
  setVolume(myAudioSettings.volume(), false);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::toggleMute()
{
  const bool wasMuted = (myVolumeFactor == 0.F);
  mute(!wasMuted);

  myOSystem.frameBuffer().showTextMessage(
    std::format("Sound {}", !myAudioSettings.enabled()
      ? "disabled"
      : (wasMuted ? "unmuted" : "muted")));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SoundSDL::pause(bool enable)
{
  ASSERT_MAIN_THREAD;

  const bool wasPaused = std::exchange(myPaused, enable);
  if(myIsInitializedFlag)
  {
    if(enable) SDL_PauseAudioStreamDevice(myStream);
    else       SDL_ResumeAudioStreamDevice(myStream);

    myWavHandler.pause(enable);
  }
  return wasPaused;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::setVolume(uInt32 volume, bool persist)
{
  if(myIsInitializedFlag && (volume <= 100))
  {
    myVolumeFactor = myAudioSettings.enabled() && !myMuted
      ? FLT(volume) / 100.F
      : 0.F;

    // The TIA has its own level under the master volume, so it can be silenced
    // while AtariVox speech and KidVid audio, on their own streams, stay audible
    const uInt32 tiaVolume = myAudioSettings.tiaVolume();

    SDL_SetAudioStreamGain(myStream, myVolumeFactor * FLT(tiaVolume) / 100.F);
    myWavHandler.setVolumeFactor(myVolumeFactor);
    if(mySpeechStream)
      SDL_SetAudioStreamGain(mySpeechStream, myVolumeFactor);

    if(persist)
      myAudioSettings.setVolume(volume);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::queueSpeech(sShortSpan samples, uInt32 sampleRate)
{
  if(!myIsInitializedFlag || samples.empty() || sampleRate == 0)
    return;

  // One stream for the whole session, so successive queues play seamlessly
  if(mySpeechStream == nullptr || mySpeechRate != sampleRate)
  {
    if(mySpeechStream)
      SDL_DestroyAudioStream(mySpeechStream);

    const SDL_AudioSpec spec = { SDL_AUDIO_S16, 1, I32(sampleRate) };
    mySpeechStream = SDL_CreateAudioStream(&spec, nullptr);
    if(mySpeechStream == nullptr)
      return;

    if(!SDL_BindAudioStream(SDL_GetAudioStreamDevice(myStream), mySpeechStream))
    {
      SDL_DestroyAudioStream(mySpeechStream);
      mySpeechStream = nullptr;
      return;
    }
    mySpeechRate = sampleRate;
    SDL_SetAudioStreamGain(mySpeechStream, myVolumeFactor);
  }

  SDL_PutAudioStreamData(mySpeechStream, samples.data(),
                         I32(samples.size() * sizeof(Int16)));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::stopSpeech()
{
  if(mySpeechStream)
    SDL_ClearAudioStream(mySpeechStream);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::flushSpeech()
{
  // The resampler holds back the last samples until more arrive; let them go
  if(mySpeechStream)
    SDL_FlushAudioStream(mySpeechStream);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 SoundSDL::speechQueued() const
{
  if(mySpeechStream == nullptr || mySpeechRate == 0)
    return 0;

  const int bytes = SDL_GetAudioStreamQueued(mySpeechStream);

  return bytes > 0 ? U32(bytes / sizeof(Int16)) * 1000 / mySpeechRate : 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::adjustVolume(int direction)
{
  Int32 percent = myAudioSettings.volume();
  percent = BSPF::clamp(percent + direction * 2, 0, 100);

  // Enable audio if it is currently disabled
  const bool enabled = myAudioSettings.enabled();

  if(percent > 0 && direction && !enabled)
  {
    setEnabled(true);
    myOSystem.console().initializeAudio();
  }
  // Changing the volume also unmutes
  myMuted = false;
  setVolume(percent);

  // Now show an onscreen message
  myOSystem.frameBuffer().showGaugeMessage("Master volume",
    percent ? std::format("{}%", percent) : "Off",
    percent);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
string SoundSDL::about() const
{
  const string_view presetStr = [this] -> string_view {
    switch(myAudioSettings.preset())
    {
      using enum AudioSettings::Preset;
      case custom:                  return "Custom\n";
      case lowQualityMediumLag:     return "Low quality, medium lag\n";
      case highQualityMediumLag:    return "High quality, medium lag\n";
      case highQualityLowLag:       return "High quality, low lag\n";
      case ultraQualityMinimalLag:  return "Ultra quality, minimal lag\n";
      default:                      return "\n";
    }
  }();

  const string_view resampleStr = [this] -> string_view {
    switch(myAudioSettings.resamplingQuality())
    {
      using enum AudioSettings::ResamplingQuality;
      case nearestNeighbour: return "Quality 1, nearest neighbor\n";
      case lanczos_2:        return "Quality 2, Lanczos (a = 2)\n";
      case lanczos_3:        return "Quality 3, Lanczos (a = 3)\n";
      default:               return "\n";
    }
  }();

  return std::format(
    "Sound enabled:\n"
    "  Volume:   {}%\n"
    "  Channels: {}{}\n"
    "  Low-pass: {}\n"
    "  Preset:   {}"
    "    Sample rate:   {} Hz\n"
    "    Resampling:    {}"
    "    Headroom:      {:.1f} frames\n"
    "    Buffer size:   {:.1f} frames\n",
    myAudioSettings.volume(),
    U32(mySpec.channels),
    myAudioQueue->isStereo() ? " (Stereo)" : " (Mono)",
    myAudioSettings.lowPass() ? "On" : "Off",
    presetStr,
    U32(mySpec.freq),
    resampleStr,
    0.5 * myAudioSettings.headroom(),
    0.5 * myAudioSettings.bufferSize()
  );
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::initResampler()
{
  const Resampler::NextFragmentCallback nextFragmentCallback = [this] -> Int16* {
    Int16* nextFragment = nullptr;

    if(myUnderrun)
      nextFragment = myAudioQueue->size() >= myEmulationTiming->prebufferFragmentCount()
        ? myAudioQueue->dequeue(myCurrentFragment)
        : nullptr;
    else
      nextFragment = myAudioQueue->dequeue(myCurrentFragment);

    myUnderrun = nextFragment == nullptr;
    if(nextFragment)
      myCurrentFragment = nextFragment;

    return nextFragment;
  };
  const Resampler::Format formatFrom =
    Resampler::Format(myEmulationTiming->audioSampleRate(),
    myAudioQueue->fragmentSize(), myAudioQueue->isStereo());
  const Resampler::Format formatTo =
    Resampler::Format(mySpec.freq, 1024, mySpec.channels > 1);
  const bool lowPass = myAudioSettings.lowPass();

  switch(myAudioSettings.resamplingQuality())
  {
    using enum AudioSettings::ResamplingQuality;
    case nearestNeighbour:
      myResampler = std::make_unique<SimpleResampler>(formatFrom, formatTo,
                                                 nextFragmentCallback, lowPass);
      break;

    case lanczos_2:
      myResampler = std::make_unique<LanczosResampler>(formatFrom, formatTo,
                                                  nextFragmentCallback, 2, lowPass);
      break;

    case lanczos_3:
      myResampler = std::make_unique<LanczosResampler>(formatFrom, formatTo,
                                                  nextFragmentCallback, 3, lowPass);
      break;

    default:
      throw std::runtime_error("invalid resampling quality");
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::audioCallback(void* object, SDL_AudioStream* stream,
                             int additional_amt, int)
{
  auto* self = static_cast<SoundSDL*>(object);
  if(self->myResampler)
  {
    std::vector<uInt8>& buf = self->myBuffer;

    // Make sure we always have enough room in the buffer
    if(std::cmp_greater(additional_amt, buf.size()))
      buf.resize(additional_amt);

    // The stream is 32-bit float (even though this callback is 8-bits), since
    // the resampler and TIA audio subsystem always generate float samples
    auto* s = reinterpret_cast<float*>(buf.data());
    // SDL documents additional_amt as a byte count, never negative, so the
    // unsigned shift below is fine
    self->myResampler->fillFragment(s, U32(additional_amt) >> 2U);

    SDL_PutAudioStreamData(stream, buf.data(), additional_amt);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SoundSDL::playWav(const string& fileName, uInt32 position, uInt32 length)
{
  if(myStream)
    return myWavHandler.play(SDL_GetAudioStreamDevice(myStream),
                             fileName, position, length);
  else
    return false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::stopWav()
{
  myWavHandler.stop();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
uInt32 SoundSDL::wavSize() const
{
  return myWavHandler.size();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SoundSDL::WavHandler::play(SDL_AudioDeviceID device,
    const string& fileName, uInt32 position, uInt32 length)
{
  // One stream is created on first use, then reused for every WAV
  if(myStream == nullptr)
  {
    myStream = SDL_CreateAudioStream(nullptr, nullptr);
    if(myStream == nullptr)
      return false;
    if(!SDL_SetAudioStreamGetCallback(myStream, WavHandler::wavCallback, this) ||
       !SDL_BindAudioStream(device, myStream))
    {
      SDL_DestroyAudioStream(myStream);  myStream = nullptr;
      return false;
    }
    SDL_SetAudioStreamGain(myStream, myVolumeFactor);
  }

  // Reuse a loaded WAV, else load it over the less recently played one;
  // wavCallback never reads that one, so loading needs no lock
  const auto loaded = std::ranges::find_if(myWavs, [&](const Wav& w) { // NOLINT(readability-qualified-auto)
    return w.buffer && w.name == fileName;
  });
  const size_t idx = loaded != myWavs.end() ? SZT(loaded - myWavs.begin()) : 1 - myLast;
  const Wav& wav = myWavs[idx];
  if(loaded == myWavs.end() && !load(myWavs[idx], fileName))
  {
    // Whatever was playing stops, as when this WAV can't be started below
    stop();
    return false;
  }

  // wavCallback runs under this same lock, so it never sees a half-changed WAV
  SDL_LockAudioStream(myStream);
  const bool started = [&] -> bool {
    // Stop the current WAV, dropping whatever of it is still queued
    myRemaining = 0;
    SDL_ClearAudioStream(myStream);

    if(position > wav.length || !SDL_SetAudioStreamFormat(myStream, &wav.spec, nullptr))
      return false;

    myLast = idx;
    myRemaining = length
      ? std::min(length, wav.length - position)
      : wav.length - position;
    myPos = wav.buffer + position;

    return true;
  }();
  SDL_UnlockAudioStream(myStream);
  myPlaying = started;

  return started;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SoundSDL::WavHandler::load(Wav& wav, const string& fileName)
{
  release(wav);

  // The file may be an entry in a ZIP archive
  ByteArray file;
  try
  {
    FSNode(fileName, FSNode::ZipMode::Data).read(file);
  }
  catch(const std::runtime_error&)
  {
    return false;
  }

  if(!SDL_LoadWAV_IO(SDL_IOFromConstMem(file.data(), file.size()), true,
                     &wav.spec, &wav.buffer, &wav.length))
    return false;

  wav.name = fileName;
  return true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::release(Wav& wav)
{
  SDL_free(wav.buffer);
  wav = Wav{};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::stop()
{
  if(myPlaying)
  {
    // Clean up under the stream lock, as in play(); the WAV stays loaded
    SDL_LockAudioStream(myStream);
    myRemaining = 0;
    SDL_ClearAudioStream(myStream);
    SDL_UnlockAudioStream(myStream);
    myPlaying = false;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::close()
{
  stop();
  SDL_DestroyAudioStream(myStream);  myStream = nullptr;
  for(auto& wav: myWavs)
    release(wav);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::rebind(SDL_AudioDeviceID device) const
{
  if(myStream)
    SDL_BindAudioStream(device, myStream);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::setVolumeFactor(float volumeFactor)
{
  myVolumeFactor = volumeFactor;
  if(myStream)
    SDL_SetAudioStreamGain(myStream, myVolumeFactor);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::pause(bool state) const
{
  if(myStream)
  {
    if(state) SDL_PauseAudioStreamDevice(myStream);
    else      SDL_ResumeAudioStreamDevice(myStream);
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SoundSDL::WavHandler::wavCallback(void* object, SDL_AudioStream* stream,
                                       int additional_amt, int)
{
  auto* self = static_cast<WavHandler*>(object);
  auto len = U32(additional_amt);
  auto& remaining = self->myRemaining;

  if(remaining)
  {
    if(self->mySpeed != 1.0)
      len = U32(std::round(len / self->mySpeed));

    if(len > remaining)  // NOLINT(readability-use-std-min-max)
      len = remaining;

    SDL_PutAudioStreamData(stream, self->myPos, len);

    self->myPos += len;
    remaining -= len;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SoundSDL::WavHandler::~WavHandler()
{
  ASSERT_MAIN_THREAD;

  for(const auto& wav: myWavs)
    SDL_free(wav.buffer);
}

#endif  // SOUND_SUPPORT
