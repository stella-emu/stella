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

#include <cmath>

#include "SpeakJetChip.hxx"
#include "SpeakJetTables.hxx"
#include "SpeakJetMSA.hxx"

namespace {
  using namespace SpeakJetChip;
  using Registers = SpeakJetSynth::Registers;

  // Levels are measured after a Reset, at its master volume: what one volume
  // step gives, of a plain sine and of a grain
  constexpr double FIT_MASTER = SpeakJet::INITIAL_VOLUME;
  constexpr double PLAIN_VOLUME = 127.0 / (VOLUME_STEP * FIT_MASTER);
  constexpr double GRAIN_VOLUME = PLAIN_VOLUME * ENVELOPE_PEAK;

  // Where in a sound each state is measured, as a share of its length: a
  // glide's onset, then the start and end states
  constexpr double ONSET_AT = 0.15, START_AT = 0.3, END_AT = 0.93;

  // Under this share of its state's loudest, an oscillator is all but silent
  constexpr double QUIET_LEVEL = 0.1;

  // JH, VV, ZZ and ZH: made as the continuants are, plus their noise
  constexpr int FIRST_VOICED_FRICATIVE = 165, LAST_VOICED_FRICATIVE = 168;

  // DH and the voiced stops: a voice bar, then their release
  constexpr int FIRST_VOICED_STOP = 169, LAST_VOICED_STOP = 181;

  // A stop's voice bar is oscillator 1 alone near 266Hz, a final stop's fading
  // at about 0.17; the release takes over half way, but where a bar is held
  constexpr double VOICE_BAR_HZ = 266.0;
  constexpr double FINAL_BAR_LEVEL = 0.17;

  // After EG and OG it is all but silent
  constexpr double VELAR_FINAL_BAR_LEVEL = 0.06;
  constexpr double RELEASE_AT = 0.5;

  // BE BO DE DO hold their bar this long at the Reset's Speed whatever follows
  constexpr double VOICE_BAR_MS = 27.0;

  // The sound before them fades to the bar's level over this long
  constexpr double BAR_FADE_MS = 31.0;
  constexpr bool holdsBar(int code)
  {
    return code == 170 || code == 171 || code == 174 || code == 175;
  }

  // GE and GO hold theirs, the second formant weak in it, after a closure
  constexpr double VELAR_BAR_MS = 34.0;
  constexpr bool velarBar(int code)
  {
    return code == 178 || code == 179;
  }
  constexpr double barMs(int code)
  {
    return velarBar(code) ? VELAR_BAR_MS : VOICE_BAR_MS;
  }

  // And then their release this long, before a voiced sound
  constexpr double releaseMs(int code)
  {
    return code == 170 ? 23.0 : code == 171 ? 23.0 : code == 174 ? 34.0
         : code == 175 ? 28.0 : 10.0;
  }

  // A voiced stop starting a syllable (BE BO DE DO GE GO) or ending one
  constexpr bool initialStop(int code)
  {
    return code == 170 || code == 171 || code == 174 || code == 175 ||
           code == 178 || code == 179;
  }
  constexpr bool finalStop(int code)
  {
    return code == 172 || code == 173 || code == 176 || code == 177 ||
           code == 180 || code == 181;
  }

  // Voicing after a voiceless stop starts this long before its noise ends
  constexpr double HAND_OVER_MS = 10.0;

  // EK between sounds, in Speed ticks: a silent closure, its noise, silence;
  // no join on either side moves its time or the sound before's
  constexpr int EK = 196;
  constexpr double EK_CLOSURE_TICKS = 17.0;
  constexpr double EK_TAIL_TICKS = 4.0;

  // TT KE KO said again start over: each copy's silence first, in Speed ticks
  constexpr double sayOverTicks(int code)
  {
    return code == 191 ? 13.0 : code == 194 ? 19.0 : code == 195 ? 19.0 : 0.0;
  }

  // A stop's closure at a Speed, stretched by Fast and Slow; EK's in ticks
  double closureOf(int code, uInt8 speed, double stretch)
  {
    return code == EK
        ? EK_CLOSURE_TICKS * TICK_MS[std::min(speed, SpeakJet::MAX_SPEED)] * stretch
        : SpeakJetTables::closureMs(U8(code)) * (stretch * SpeakJetTables::speedFactor(speed));
  }

  // How far a join may stretch or shrink the sound before it
  constexpr double JOIN_MIN_SCALE = 0.5;
  constexpr double JOIN_MAX_SCALE = 2.0;

  // Out of a vowel into a nasal or liquid the chip moves on this much sooner
  // than the join alone says, the total unchanged
  constexpr double NASAL_LEAD_MS = 24.0;

  // A vowel running straight into a nasal or liquid
  constexpr bool leadsIn(int from, int to)
  {
    return ((from >= 128 && from <= 139) || (from >= 149 && from <= 164)) &&
           to >= 140 && to <= 148;
  }

  // The effects that keep a voice's pitch pulses
  constexpr bool pulsed(int code)
  {
    return code > SpeakJet::LAST_ALLOPHONE &&
           EFFECTS[SZT(code - SpeakJet::LAST_ALLOPHONE - 1)].enveloped;
  }

  // Voicing after these starts from nothing: CH and the voiceless stops
  constexpr bool stopsVoicing(int code)
  {
    return code == 182 || (code >= 191 && code <= 199);
  }

  // TT KE KO sound this much longer at the Reset's Speed before another
  // sound, which a voiced sound after them gives up
  constexpr double burstExtraMs(int code)
  {
    return code == 191 ? 9.0 : code == 194 ? 8.0 : code == 195 ? 5.0 : 0.0;
  }

  // Into a voiced sound TT KE KO keep this share of the join and this much
  // more, at the Reset's Speed; the voiced sound takes the rest
  constexpr double STOP_JOIN_SHARE = 0.565;
  constexpr double stopJoinMs(int code)
  {
    return code == 191 ? 2.0 : code == 195 ? 8.0 : 0.0;
  }
  constexpr bool sharesJoin(int code)
  {
    return code == 191 || code == 194 || code == 195;
  }

  // The voiceless stops: TT TU TS KE KO EK OK PE PO
  constexpr bool voicelessStop(int code)
  {
    return code >= 191 && code <= 199;
  }

  // The voiceless fricatives: HE HO WH FF SE SO SH TH
  constexpr bool voicelessFricative(int code)
  {
    return code >= 183 && code <= 190;
  }

  // They sound this much shorter between voiced sounds than their length and
  // joins give
  constexpr double hissLessMs(int code)
  {
    constexpr std::array<double, 8> less = {{ 8.0, 6.0, 32.0, 12.0, 14.0, 32.0, 14.0, 7.0 }};
    return voicelessFricative(code) ? less[SZT(code - 183)] : 0.0;
  }

  // A sound this much longer than the chip's look ahead is judged from there
  constexpr double END_JUDGE_MS = 20.0;

  // The continuants end a run in steps; the voiced fricatives and stops fade
  // plainly over this long
  constexpr int LAST_STEPPED = 164;
  constexpr double STOP_END_MS = 20.0;

  // A voiced sound takes over from a pulsed effect in this long
  constexpr double EFFECT_JOIN_MS = 23.0;

  // JH ends a run over this long, as a noise does
  constexpr int JH = 165;
  constexpr double JH_END_MS = 10.0;

  // PE and PO, a low sine with a little noise
  constexpr int PE = 198, PO = 199;

  // The chip looks this long before a run's end, as Speed, Fast and Slow time
  // it, for a sound to carry on into; seeing none, the run ends, whatever
  // arrives after
  constexpr double END_LEAD_MS = 35.0;

  // SCP R stops a sound at its part's end if it comes 'lead' ticks before
  // it, or holds the registers within 'lead' of the sound's end (scp4-scp6);
  // effects count program ticks, speech the Reset's tick; part 0 = one part
  struct Cut { int code; double part; double lead; };
  constexpr std::array<Cut, 8> CUTS = {{
    { 128, 28.0, 14.0 },   // IY
    { 136, 31.0, 16.0 },   // AW, the lead the middle of its bracket
    { 156, 26.0, 11.0 },   // OWIY
    { 213, 138.0, 19.0 },  // A3, the lead the middle of its bracket
    { 216, 60.0, 26.0 },   // A6
    { 230, 59.0, 22.0 },   // C0
    { 243, 0.0, 25.0 },    // D3
    { 254, 138.0, 9.0 }    // M2
  }};

  // Held registers stop over this long at a Reset or Volume 0, and over the
  // second for a pause, a phrase end or a sound (scp5, at the Reset's Speed)
  constexpr double HOLD_STOP_MS = 9.0;
  constexpr double HOLD_RELEASE_MS = 43.0;

  // A noise sound ramps in over this long, and out over the second
  constexpr double NOISE_RAMP_MS = 1.5;
  constexpr double NOISE_END_MS = 11.0;

  // FF SE SH TH end over their own time; TT's burst stops without a fade
  constexpr double noiseEndMs(int code)
  {
    return code == 186 ? 5.0 : code == 187 ? 17.0 : code == 190 ? 4.0
         : code == 191 ? 0.0 : NOISE_END_MS;
  }

  // And ending a run sound this much shorter at the Reset's Speed, JH too
  constexpr double hissEndLessMs(int code)
  {
    return code == 165 ? -4.5 : code == 186 ? -3.0 : code == 187 ? 9.5
         : code == 189 ? 7.5 : code == 190 ? 0.5 : 0.0;
  }

  // A measured state as registers in the chip's whole steps, Bend's offset on
  // every sounding oscillator, the code's noise; a negative frequency is silent
  Registers registersFor(const State& state, int code, uInt8 bend)
  {
    const double offset = BEND_HZ[bend] - BEND_HZ[SpeakJet::INITIAL_BEND];
    Registers r;
    for(size_t k = 0; k < 3; ++k)
    {
      r.hz[k] = state.hz[k] > 0.0 ? std::round(state.hz[k] + offset) : state.hz[k];
      r.volume[k] = std::min(31.0, std::round(state.level[k] * GRAIN_VOLUME));
    }
    if(code >= SpeakJet::FIRST_SOUND && code <= SpeakJet::LAST_ALLOPHONE)
    {
      const NoiseRegisters& noise = NOISE_REGISTERS[SZT(code - SpeakJet::FIRST_SOUND)];
      r.hz = {r.hz[0], r.hz[1], r.hz[2], DBL(noise.hz4), DBL(noise.hz5)};
      r.volume = {r.volume[0], r.volume[1], r.volume[2], DBL(noise.volume4), DBL(noise.volume5)};
      r.distortion = DBL(noise.distortion);
      r.noiseHalf = noise.half;
    }
    return r;
  }

  // A sound effect's registers at a whole tick of its program, sliding between
  // breakpoints, with Bend; 'envelope' gets the Hz its envelope runs over Pitch
  Registers effectRegisters(const Effect& fx, double tick, uInt8 bend, double& envelope)
  {
    const auto* first = &EFFECT_POINTS[fx.first];
    const auto* last = first + fx.count - 1;
    const auto* at = first;
    while(at < last && DBL((at + 1)->tick) <= tick)
      ++at;

    const auto* next = at < last ? at + 1 : at;
    const double p = next != at && tick > DBL(at->tick)
        ? (tick - DBL(at->tick)) / DBL(next->tick - at->tick) : 0.0;
    const double offset = BEND_UNITS * (DBL(bend) - DBL(SpeakJet::INITIAL_BEND)) +
                          (bend < SpeakJet::INITIAL_BEND ? BEND_LOW_UNITS : 0.0);
    const auto slide = [p](double from, double to) { return std::round(from + p * (to - from)); };
    Registers r;
    r.enveloped = at->envelope >= 0;
    for(size_t k = 0; k < 5; ++k)
    {
      const double hz = slide(at->hz[k], next->hz[k]) + offset;
      r.hz[k] = hz < 0.0 ? hz + REGISTER_WRAP : hz;
      r.volume[k] = slide(at->volume[k], next->volume[k]);
    }
    r.distortion = slide(at->distortion, next->distortion);
    envelope = !r.enveloped ? 0.0
             : next->envelope >= 0 ? slide(at->envelope, next->envelope) : DBL(at->envelope);
    return r;
  }

  // A sound's end state; an initial stop whose release is measured hands the
  // voice on from there (a final one's release comes after its bar)
  State endState(int code)
  {
    State end = SOUNDS[SZT(code - SpeakJet::FIRST_SOUND)].end;
    for(const auto& release: RELEASES)
      if(release.code == code && !finalStop(code))
        end.hz = release.hz;
    return end;
  }

  // A silent or all but silent oscillator takes the other side's frequency,
  // so it does not slide
  Registers settle(Registers r, const Registers& other)
  {
    const double loudest = std::max({r.volume[0], r.volume[1], r.volume[2]});
    for(size_t k = 0; k < 3; ++k)
      if(r.hz[k] < 0.0 || r.volume[k] < QUIET_LEVEL * loudest)
      {
        r.hz[k] = other.hz[k] > 0.0 ? other.hz[k] : r.hz[k] > 0.0 ? r.hz[k] : 500.0;
        r.volume[k] = 0.0;
      }
    return r;
  }
}  // namespace

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
SpeakJetMSA::SpeakJetMSA(Lookahead lookahead)
  : myLookahead{std::move(lookahead)}
{
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::voices(int code)
{
  return ((code >= SpeakJet::FIRST_SOUND && SpeakJet::isContinuant(U8(code))) ||
          (code >= FIRST_VOICED_FRICATIVE && code <= LAST_VOICED_FRICATIVE)) &&
         SOUNDS[SZT(code - SpeakJet::FIRST_SOUND)].voiced;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::voicedStop(int code)
{
  return code >= FIRST_VOICED_STOP && code <= LAST_VOICED_STOP &&
         SOUNDS[SZT(code - SpeakJet::FIRST_SOUND)].voiced;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::voicedThrough(int code)
{
  return voices(code) || voicedStop(code);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::slewScale(uInt8 speed)
{
  return 1.0 / SpeakJetTables::speedFactor(speed);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::pitchHz(uInt8 setting)
{
  const double p = BSPF::clamp(DBL(setting), PITCH_HZ.front()[0], PITCH_HZ.back()[0]);
  for(size_t i = 1; i < PITCH_HZ.size(); ++i)
    if(p <= PITCH_HZ[i][0])
      return PITCH_HZ[i - 1][1] + (p - PITCH_HZ[i - 1][0]) /
             (PITCH_HZ[i][0] - PITCH_HZ[i - 1][0]) * (PITCH_HZ[i][1] - PITCH_HZ[i - 1][1]);
  return PITCH_HZ.back()[1];
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::voiceHz(uInt8 setting)
{
  // Pitch 0 keeps the table's lowest pitch
  if(setting == 0)
    return pitchHz(setting);
  const uInt32 step = U32(setting) * 65536 / 8000;
  return CHIP_RATE / DBL(65536 / step + 1);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::silence()
{
  mySegments.clear();
  myPos = 0;
  myAfterPause = false;
  myClosureMs = 0.0;
  myHandOverMs = 0.0;
  myJoin = {};
  myJumpWait = false;
  myHold = false;
  myHoldFade = 0;
  mySoundDone = true;
  rest();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::rest()
{
  myLive = false;
  myColdNext = true;
  myLastCode = -1;
  myLastKind = Kind::Quiet;
  myLastSound = -1;
  myPastRelease = 0;

  // Time passes unsaid, so the output stage is at rest; nothing rings on, as
  // the chip's apparent decay is only its output's DC settling
  mySynth.reset();
  mySounding = false;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::setParam(SpeakJet::Param param, uInt8 value)
{
  switch(param)
  {
    case SpeakJet::Param::Volume:
      myVolume = value;
      if(value == 0)
        release(HOLD_STOP_MS);
      break;
    case SpeakJet::Param::Speed:   mySpeed = value;   break;
    case SpeakJet::Param::Pitch:   myPitch = value;   break;
    case SpeakJet::Param::Bend:
      // Higher would index past every per-Bend table
      myBend = std::min(value, SpeakJet::MAX_BEND);
      break;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::endOfPhrase()
{
  release(HOLD_RELEASE_MS);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::reset()
{
  release(HOLD_STOP_MS);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::release(double ms)
{
  if(!myHold || myHoldFade > 0)
    return;

  myHoldFadeLength = std::max(size_t{1}, SZT(ms * SpeakJetSynth::RATE / 1000.0));
  myHoldFade = myHoldFadeLength;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::held()
{
  // Whatever comes next waits for the held sound to fade
  if(!mySegments.empty())
    release(HOLD_RELEASE_MS);
  if(myHoldFade == 0)
    return synth(myRegs) * SpeakJetTables::SPEECH_GAIN;

  Registers regs = myRegs;
  regs.master *= DBL(myHoldFade) / DBL(myHoldFadeLength);
  const double y = synth(regs) * SpeakJetTables::SPEECH_GAIN;
  if(--myHoldFade == 0)
  {
    // Faded out, so what comes next starts as after a pause
    myHold = false;
    myLive = false;
    myColdNext = true;
    myLastCode = -1;
    myLastKind = Kind::Quiet;
    myLastSound = -1;
  }
  return y;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::cut()
{
  // Nothing the cleared buffer held is left to join or close into
  myClosureMs = 0.0;
  myHandOverMs = 0.0;
  if(myHold || mySegments.empty())
    return;

  const Segment& s = mySegments.front();
  const auto rule = std::ranges::find(CUTS, s.code, &Cut::code);
  if(rule == CUTS.end() || std::cmp_not_equal(s.code, mySoundCode) ||
     (s.kind != Kind::Effect && s.kind != Kind::Voiced))
    return;

  // Ticks into the sound as samples: an effect's program ticks, its last
  // frames on the plain tick, or speech's tick under Speed, Fast and Slow
  const Effect* fx = s.kind == Kind::Effect
      ? &EFFECTS[SZT(s.code - SpeakJet::LAST_ALLOPHONE - 1)] : nullptr;
  const double speechTick = TICK_MS[SpeakJet::INITIAL_SPEED] * s.timing *
                            SpeakJetSynth::RATE / 1000.0;
  const auto at = [&](double ticks) {
    if(fx == nullptr)
      return ticks * speechTick;
    const double head = std::min(ticks, DBL(fx->lastFrame));
    return head * s.tick + std::max(0.0, ticks - DBL(fx->lastFrame)) * s.lastTick;
  };

  // Where the sound ends, from its start
  size_t last = 0;
  while(last + 1 < mySegments.size() && !mySegments[last].last)
    ++last;
  const double start = DBL(mySoundPos - myPos);
  double end = start;
  for(size_t i = 0; i <= last; ++i)
    end += DBL(mySegments[i].samples);
  const double total = fx != nullptr ? DBL(fx->ticks) : (end - start) / speechTick;
  const double endLead = at(total) - at(std::max(0.0, total - rule->lead));
  const double now = DBL(mySoundPos);

  if(rule->part > 0.0 && now < at(rule->part - rule->lead))
  {
    // It stops at the part's end, as a sound with nothing after it
    double from = start;
    for(size_t i = 0; i <= last; ++i)
    {
      Segment& seg = mySegments[i];
      if(i == last || from + DBL(seg.samples) >= at(rule->part))
      {
        const double keep = std::max(at(rule->part) - from, i == 0 ? DBL(myPos + 1) : 1.0);
        seg.samples = std::min(seg.samples, SZT(keep));
        seg.last = true;
        seg.ringsOut = seg.kind == Kind::Effect;
        mySegments.erase(mySegments.begin() + I64(i) + 1, mySegments.end());
        break;
      }
      from += DBL(seg.samples);
    }
    myJoin = {};
  }
  else if(now >= end - endLead)
  {
    // Too late to drop the next part and too late for the end: the
    // registers stay as they are until something writes them
    mySegments.clear();
    myPos = 0;
    myJoin = {};
    myHold = true;
    myHoldFade = 0;
    myLastCode = -1;
    myColdNext = true;
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::play(const SpeakJet::Utterance& utterance)
{
  const uInt8 code = utterance.code;
  const auto index = SZT(code - SpeakJet::FIRST_SOUND);

  // A run the chip let end for want of a sound is over: this one starts as
  // after silence
  if(myStarved)
  {
    myLastCode = -1;
    myColdNext = true;
    myJoin = {};
    myHandOverMs = 0.0;
  }

  // The sound coming next, a copy bringing its own; until the chip can see
  // what follows, nothing does
  const Next next = utterance.more
      ? Next{code, mySpeed, utterance.scalePct} : myLookahead();

  // Speed stretches part of a sound and leaves the rest; Fast and Slow then
  // stretch that part's tick, all but its last ticks into silence
  const double lenMs = LENGTH_MS[index];
  const double fixedMs = BSPF::clamp(SpeakJetTables::fixedMs(code), -lenMs / 2, lenMs / 2);
  const double speedTiming = SpeakJetTables::speedFactor(mySpeed);
  const double fastSlow = stretch(utterance.scalePct, mySpeed);
  const double timing = fastSlow * speedTiming;
  const double bodyMs = (lenMs - fixedMs) * speedTiming;
  const double lastMs = next.code >= 0 ? 0.0 : std::min(bodyMs,
      SPEECH_LAST_TICKS * TICK_MS[SpeakJet::INITIAL_SPEED] * speedTiming);
  double ms = fixedMs + (bodyMs - lastMs) * fastSlow + lastMs;

  // An effect runs its program on the tick Speed sets, a pulsed one with the
  // timing of speech, all but its last frame stretched by Fast and Slow
  double tickMs = 0.0, lastTickMs = 0.0;
  if(code > SpeakJet::LAST_ALLOPHONE)
  {
    const Effect& fx = EFFECTS[SZT(code - SpeakJet::LAST_ALLOPHONE - 1)];
    lastTickMs = fx.enveloped ? TICK_MS[SpeakJet::INITIAL_SPEED] * speedTiming
                              : TICK_MS[std::min(mySpeed, SpeakJet::MAX_SPEED)];
    tickMs = lastTickMs * fastSlow;
    ms = DBL(fx.lastFrame) * tickMs + DBL(fx.ticks - fx.lastFrame) * lastTickMs;
  }

  // Below the default Pitch a voiced sound keeps its length; above, the law
  const bool voiced = SpeakJet::isVoiced(code);
  const bool held = myPitch <= SpeakJet::INITIAL_PITCH && voices(code);
  const double pitchLaw = voiced && !held ? SpeakJetTables::phraseDuration(myPitch) : 1.0;
  ms *= pitchLaw;

  // The same sound again carries on, taking what a copy adds, or is said
  // over at its own length after its silence
  const bool again = std::cmp_equal(code, myLastCode);
  const bool flowingIn = myLastCode >= 0;
  const bool saidOver = again && sayOverTicks(code) > 0.0;
  const double overMs = saidOver
      ? sayOverTicks(code) * TICK_MS[std::min(mySpeed, SpeakJet::MAX_SPEED)] * fastSlow : 0.0;
  if(again && !saidOver)
  {
    if(const auto repeatMs = SpeakJetTables::repeatMs(code))
      ms = *repeatMs * timing * pitchLaw;
    else
      ms += SpeakJetTables::joinMs(code, code) * timing;
  }
  if(leadsIn(myLastCode, code))
    ms += NASAL_LEAD_MS * timing;

  // A stop before it may have given it time to start under its noise
  ms += myHandOverMs;
  myHandOverMs = 0.0;

  // The join with the sound coming next, whose Speed it takes, and a stop
  // its closure.  Until the chip can see what follows, the join stays open
  const bool seen = utterance.more || next.code >= 0 || next.pause;
  const double baseMs = ms;
  double closureMs = 0.0;
  if((holdsBar(code) || velarBar(code)) && !again && next.code >= 0 &&
     next.code != code && voicedThrough(next.code))
  {
    // Bar and release keep their own time before a voiced sound, which
    // takes the difference, the pair's time staying what it was
    const double joined = BSPF::clamp(ms + extra(code, next, closureMs),
                                      ms * JOIN_MIN_SCALE, ms * JOIN_MAX_SCALE);
    ms = (barMs(code) + releaseMs(code)) * timing;
    myHandOverMs = joined - ms;
  }
  else if(next.code >= 0 && next.code != code && ms > 0.0)
    ms = joinedMs(code, next, ms, closureMs);

  // A burst's own time once another sound is seen to follow, and a hiss's
  const double burstMs = next.code >= 0 && next.code != code ? burstExtraMs(code) * timing : 0.0;
  ms += burstMs;
  if(flowingIn && next.code >= 0)
    ms = std::max(ms / 2, ms - hissLessMs(code) * timing);
  const double endLessMs = next.code < 0 ? std::min(ms / 2, hissEndLessMs(code) * timing) : 0.0;
  ms -= endLessMs;

  // A pause does not take away the closure of a stop after it
  if(myAfterPause)
    quiet(closureOf(code, mySpeed, fastSlow), Kind::Closure);
  myAfterPause = false;

  // A stop opens with the closure the sound before it left room for
  if(myClosureMs > 0.0)
    quiet(myClosureMs, Kind::Closure);
  myClosureMs = 0.0;
  quiet(overMs, Kind::Closure);

  const bool flowing = myLastCode >= 0;
  myLastCode = code;
  const size_t before = mySegments.size();
  if(voicedThrough(code))
    expand(code, ms, !again || !SpeakJetTables::holdsRepeat(code), next.code, timing);
  else
  {
    unvoiced(code, ms, tickMs, lastTickMs);
    if(stopsVoicing(code))
      myColdNext = true;
  }
  const size_t sound = mySegments.size();

  // Between two sounds a quiet code takes time its sound does not have; a
  // voiceless fricative's hiss runs on through it
  const double padMs = code == EK
      ? EK_TAIL_TICKS * TICK_MS[std::min(mySpeed, SpeakJet::MAX_SPEED)] * fastSlow
      : DBL(SpeakJetTables::quietPadMs(code)) * timing;
  if(flowing && padMs > 0.0)
  {
    quiet(padMs, Kind::Quiet, code);
    if(voicelessFricative(code) && sound > before && mySegments.size() > sound &&
       mySegments[sound - 1].kind == Kind::Noise)
    {
      const size_t samples = mySegments.back().samples;
      mySegments.back() = mySegments[sound - 1];
      mySegments.back().samples = samples;
    }
  }
  myClosureMs = closureMs;
  myJoin = {!seen && sound > before, code, baseMs, mySegments.size() - sound, endLessMs,
            seen ? 0.0 : burstExtraMs(code) * timing};
  if(next.code >= 0 && !utterance.more)
    handOver(code, next.code, mySegments.size() - sound);
  if(next.code >= 0 && voicedThrough(next.code))
    myHandOverMs -= burstMs;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::pause(uInt32 durationMs)
{
  // Speed scales a pause as it does a sound
  delay(U32(DBL(durationMs) * SpeakJetTables::speedFactor(mySpeed) + 0.5));
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::delay(uInt32 durationMs)
{
  // A pause is not a join, and voicing after it starts from nothing; even
  // the shortest is silence, which no noise carries across
  quiet(std::max(DBL(durationMs), 1000.0 / SpeakJetSynth::RATE));
  myClosureMs = 0.0;
  myHandOverMs = 0.0;
  myJoin = {};
  myLastCode = -1;
  myColdNext = true;
  myAfterPause = true;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::expand(int code, double ms, bool rearticulate, int into, double timing)
{
  const Sound& sound = SOUNDS[SZT(code - SpeakJet::FIRST_SOUND)];
  const auto total = SZT(std::max(0.0, ms) * SpeakJetSynth::RATE / 1000.0);
  if(total == 0)
    return;

  const State end = endState(code);

  // Each state is reached by one slide from wherever the registers are; a
  // glide's slides span the points its states were measured at
  struct Point { size_t from; Registers target; size_t span; bool jump; };
  const auto share = [total](double f) { return SZT(f * DBL(total)); };
  const auto regs = [&](const State& s) { return registersFor(s, code, myBend); };
  State bar = sound.start;
  vector<Point> points;
  if(!rearticulate)
    points = {{0, regs(end), 0, false}};
  else if(initialStop(code))
  {
    // The voice bar, then the release
    if(!velarBar(code))
      bar.level[1] = 0.0;
    bar.level[2] = 0.0;
    const size_t held =
        std::min(SZT(barMs(code) * timing * SpeakJetSynth::RATE / 1000.0), share(0.85));
    points = {{0, regs(bar), 0, true},
              {held, regs(end), 0, true}};
  }
  else if(finalStop(code))
  {
    // Out of the vowel, then the voice bar fading
    const bool velar = code == 180 || code == 181;
    bar = {{VOICE_BAR_HZ, sound.start.hz[1], sound.start.hz[2]},
           {velar ? VELAR_FINAL_BAR_LEVEL : FINAL_BAR_LEVEL, 0.0, 0.0}, 0.0};
    points = {{0, regs(sound.start), 0, false},
              {share(RELEASE_AT), regs(bar), 0, true}};
  }
  else if(sound.glide)
    points = {{0, regs(sound.onset), 0, false},
              {share(ONSET_AT), regs(sound.start), share(START_AT - ONSET_AT), false},
              {share(END_STATE_AT), regs(end), share(END_AT - END_STATE_AT), false}};
  else
    points = {{0, regs(sound.start), 0, false},
              {share(END_STATE_AT), regs(end), 0, false}};

  // Running straight into a stop, its entry slide ends the sound
  const auto steps = entry(code, into, timing);
  size_t slide = 0;
  for(const auto& step: steps)
    slide += step.samples;
  size_t from = total - std::min(total, slide);
  if(!steps.empty() && from > points.back().from)
    for(const auto& step: steps)
    {
      points.push_back({from, step.target, step.span, false});
      from += step.samples;
    }

  for(size_t i = 0; i < points.size(); ++i)
  {
    const size_t until = i + 1 < points.size() ? points[i + 1].from : total;
    if(until <= points[i].from)
      continue;
    mySegments.push_back({
      .samples = until - points[i].from,
      .target = points[i].target,
      .span = points[i].span,
      .jump = points[i].jump,
      .kind = Kind::Voiced,
      .code = code,
      .last = i + 1 == points.size(),
      .speed = mySpeed,
      .pitch = myPitch,
      .master = myVolume,
      .timing = timing
    });
  }
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::stretch(uInt32 scalePct, uInt8 speed)
{
  const uInt8 s = std::min(speed, SpeakJet::MAX_SPEED);
  if(scalePct == SpeakJet::FAST_PCT)
    return TICK_MS[FAST_SPEED_BASE + s / 2] / TICK_MS[s];
  if(scalePct == SpeakJet::SLOW_PCT)
    return SLOW_TICK_SCALE - SLOW_TICK_FIXED_MS / TICK_MS[s];
  return 1.0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::extra(int code, const Next& next, double& closureMs) const
{
  const auto to = U8(next.code);
  // EK takes no join either side: it brings its own closure, and a stop
  // after it keeps all of its own
  if(code == EK || to == EK)
  {
    closureMs = closureOf(to, next.speed, stretch(next.scalePct, next.speed));
    return 0.0;
  }
  // Fast and Slow on the incoming sound stretch only its closure
  const double speedTiming = SpeakJetTables::speedFactor(next.speed);
  double extraMs = SpeakJetTables::joinMs(U8(code), to) * speedTiming;
  if(leadsIn(code, to))
    extraMs -= NASAL_LEAD_MS * speedTiming;
  // A held bar follows a voiced sound with no silence between them
  const double closure = holdsBar(to) && voicedThrough(code) ? 0.0
      : BSPF::clamp(extraMs, 0.0, SpeakJetTables::closureMs(to) * speedTiming);
  closureMs = closure * stretch(next.scalePct, next.speed);
  return extraMs - closure;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::joinedMs(int code, const Next& next, double ms, double& closureMs)
{
  const double joined = BSPF::clamp(ms + extra(code, next, closureMs),
                                    ms * JOIN_MIN_SCALE, ms * JOIN_MAX_SCALE);
  if(next.code > SpeakJet::LAST_ALLOPHONE)
    return joined;

  // A voiceless stop keeps part of the join, the voiced sound after it the rest
  if(sharesJoin(code) && voicedThrough(next.code))
  {
    const double joinMs = joined - ms;
    myHandOverMs = (1.0 - STOP_JOIN_SHARE) * joinMs;
    return ms + STOP_JOIN_SHARE * joinMs +
           stopJoinMs(code) * SpeakJetTables::speedFactor(next.speed);
  }
  if(!pulsed(code))
    return joined;

  // A pulsed effect gives up the same time whatever sound follows, which
  // takes the rest of the join
  const double own = std::max(ms * JOIN_MIN_SCALE, ms + SpeakJetTables::joinOutMs(U8(code)) *
                              SpeakJetTables::speedFactor(next.speed));
  myHandOverMs = joined - own;
  return own;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
vector<SpeakJetMSA::EntryStep> SpeakJetMSA::entry(int code, int into, double timing) const
{
  // The oscillators slide at the ordinary rate to the stop's entry state
  const State end = endState(code);
  const auto stop = std::ranges::find(ENTRIES, into, &Release::code);
  const bool known = stop != ENTRIES.end();
  if(!known && !holdsBar(into))
    return {};

  double slideMs = 0.0;
  if(known)
  {
    const double scale = slewScale(mySpeed);
    for(size_t k = 0; k < 3; ++k)
      if(end.hz[k] > 0.0 && end.level[k] > 0.0)
        slideMs = std::max(slideMs, std::abs(stop->hz[k] - end.hz[k]) /
                                    (SLEW_HZ_PER_MS[k] * scale));
  }
  const State at{known ? stop->hz : end.hz, end.level, end.pedestal};
  const auto slide = SZT(slideMs * SpeakJetSynth::RATE / 1000.0);
  if(!holdsBar(into))
    return {{registersFor(at, code, myBend), slide, 0}};

  // Before a held bar the volumes reach the bar's as it starts, the slide's
  // last part with them
  State bar = SOUNDS[SZT(into - SpeakJet::FIRST_SOUND)].start;
  bar.level[1] = bar.level[2] = 0.0;
  const Registers held = registersFor(bar, into, myBend);
  Registers faded = registersFor(at, code, myBend);
  for(size_t k = 0; k < 3; ++k)
    faded.volume[k] = held.volume[k];
  const auto fade = SZT(BAR_FADE_MS * timing * SpeakJetSynth::RATE / 1000.0);
  if(slide <= fade)
    return {{faded, fade, fade}};

  const double part = DBL(slide - fade) / DBL(slide);
  State via = at;
  for(size_t k = 0; k < 3; ++k)
    via.hz[k] = end.hz[k] + part * (at.hz[k] - end.hz[k]);
  return {{registersFor(via, code, myBend), slide - fade, slide - fade}, {faded, fade, fade}};
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::join()
{
  const Next next = myLookahead();
  if(next.code < 0 && !next.pause)
    return;
  myJoin.open = false;
  if(next.code < 0 || next.code == myJoin.code || mySegments.size() <= myJoin.after)
    return;

  double closureMs = 0.0;
  const double ms = joinedMs(myJoin.code, next, myJoin.ms, closureMs);
  myClosureMs = closureMs;

  // The sound's last segment takes the difference, as far as it still can
  const size_t at = mySegments.size() - 1 - myJoin.after;
  Segment& last = mySegments[at];
  const size_t least = at == 0 ? myPos + 1 : 1;
  const double samples = DBL(last.samples) +
      (ms - myJoin.ms + myJoin.endLessMs + myJoin.burstMs) * SpeakJetSynth::RATE / 1000.0;
  last.samples = std::max(least, SZT(std::max(0.0, samples)));
  // A glide's slide cut short arrives by the cut, as the chip's does
  if(last.kind == Kind::Voiced)
    last.span = std::min(last.span, last.samples);

  // Into a stop, the entry slide ends the sound
  const auto steps = last.kind == Kind::Voiced
      ? entry(myJoin.code, next.code, last.timing) : vector<EntryStep>{};
  size_t slide = 0;
  for(const auto& step: steps)
    slide += step.samples;
  if(slide > 0 && last.samples >= least + slide)
  {
    Segment tail = last;
    tail.jump = false;
    last.samples -= slide;
    last.last = false;
    size_t to = at;
    for(size_t i = 0; i < steps.size(); ++i)
    {
      tail.samples = steps[i].samples;
      tail.target = steps[i].target;
      tail.span = steps[i].span;
      tail.last = i + 1 == steps.size();
      mySegments.insert(mySegments.begin() + I32(++to), tail);
    }
  }
  handOver(myJoin.code, next.code, myJoin.after);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::handOver(int code, int next, size_t after)
{
  // The voicing's formants rise and the noise falls away together (begin()),
  // within the stop's own time; nothing between them, no closure
  if(after > 0 || mySegments.empty() || !stopsVoicing(code) || !voicedThrough(next) ||
     myClosureMs > 0.0)
    return;
  Segment& last = mySegments.back();
  if(last.kind != Kind::Noise)
    return;
  const size_t least = mySegments.size() == 1 ? myPos + 1 : 1;
  const size_t cut = std::min(SZT(HAND_OVER_MS * SpeakJetSynth::RATE / 1000.0),
                              last.samples > least ? last.samples - least : 0);
  last.samples -= cut;
  last.handsOver = true;
  myHandOverMs += DBL(cut) * 1000.0 / SpeakJetSynth::RATE;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::quiet(double ms, Kind kind, int code)
{
  const auto samples = SZT(std::max(0.0, ms) * SpeakJetSynth::RATE / 1000.0);
  if(samples == 0)
    return;

  mySegments.push_back({
    .samples = samples,
    .target = myRegs,
    .kind = kind,
    .code = code,
    .speed = mySpeed,
    .pitch = myPitch,
    .master = myVolume
  });
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::unvoiced(int code, double ms, double tickMs, double lastTickMs)
{
  const auto samples = SZT(std::max(0.0, ms) * SpeakJetSynth::RATE / 1000.0);
  if(samples == 0)
    return;

  const Registers target = registersFor(State{}, code, myBend);
  const Kind kind = code > SpeakJet::LAST_ALLOPHONE ? Kind::Effect
                  : code == PE || code == PO ? Kind::Thump
                  : target.volume[3] > 0.0 || target.volume[4] > 0.0 ? Kind::Noise : Kind::Quiet;
  mySegments.push_back({
    .samples = samples,
    .target = target,
    .kind = kind,
    .code = code,
    .last = true,
    .speed = mySpeed,
    .pitch = myPitch,
    .master = myVolume,
    .bend = myBend,
    .tick = std::max(1.0, tickMs * SpeakJetSynth::RATE / 1000.0),
    .lastTick = std::max(1.0, lastTickMs * SpeakJetSynth::RATE / 1000.0)
  });
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::synth(const SpeakJetSynth::Registers& regs)
{
  if(!mySounding)
  {
    mySynth.restart();
    mySounding = true;
  }
  return mySynth.sample(regs);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::still()
{
  mySounding = false;
  SpeakJetSynth::Registers regs = myRegs;
  regs.volume = {};
  return mySynth.sample(regs);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
size_t SpeakJetMSA::lastOfSound() const
{
  for(size_t i = 0; i < mySegments.size() && mySegments[i].kind == Kind::Voiced; ++i)
    if(mySegments[i].last)
      return i;
  return mySegments.size();
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::runsOn() const
{
  const size_t after = lastOfSound() + 1;
  if(mySegments.size() > after)
    return mySegments[after].kind == Kind::Voiced;

  // A stop's closure comes first
  const Next next = myLookahead();
  return next.code >= 0 && voicedThrough(next.code) && myClosureMs <= 0.0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::voicedNext() const
{
  for(size_t i = lastOfSound() + 1; i < mySegments.size(); ++i)
    if(mySegments[i].code >= 0)
      return mySegments[i].kind == Kind::Voiced;

  const Next next = myLookahead();
  return next.code >= 0 && voicedThrough(next.code);
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::noiseRunsOn() const
{
  if(mySegments.size() > 1)
    return mySegments[1].kind == Kind::Noise;

  // A stop's closure comes first
  const Next next = myLookahead();
  if(next.code < SpeakJet::FIRST_SOUND || next.code > SpeakJet::LAST_ALLOPHONE ||
     voicedThrough(next.code) || next.code == PE || next.code == PO || myClosureMs > 0.0)
    return false;
  const NoiseRegisters& noise = NOISE_REGISTERS[SZT(next.code - SpeakJet::FIRST_SOUND)];
  return noise.volume4 > 0 || noise.volume5 > 0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
bool SpeakJetMSA::voicingFollows() const
{
  if(mySegments.size() > 1)
    return mySegments[1].kind == Kind::Voiced && voices(mySegments[1].code);

  const Next next = myLookahead();
  return next.code >= 0 && voices(next.code) && myClosureMs <= 0.0;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
void SpeakJetMSA::begin()
{
  const Segment& s = mySegments.front();
  myEndKnown = false;
  myEndFalls = false;
  myStarved = false;

  if(s.kind != Kind::Voiced)
  {
    if(s.kind == Kind::Noise)
    {
      myRegs = s.target;
      myNoiseRunsFrom = myLastKind == Kind::Noise;
    }
    else if(s.kind == Kind::Effect)
    {
      const Effect& fx = EFFECTS[SZT(s.code - SpeakJet::LAST_ALLOPHONE - 1)];
      double envelope = 0.0;
      myRegs = effectRegisters(fx, 0.0, s.bend, envelope);
    }
    myFrom = myTo = myRegs;
    mySlide = 1;
    return;
  }

  // A jump still waiting for its period when its segment ends is taken now
  if(myJumpWait && myLive)
    myRegs = myTo;

  // Voicing from nothing starts at its state, rising from silence if cold as
  // a stop's noise before it falls away; running on, it slides there
  myJumpWait = false;
  myGlide = 0;
  myF0From = myF0;

  // Out of a pulsed effect the voicing carries on, the sound there within
  // about a period
  if(!myLive && myLastKind == Kind::Effect && myRegs.enveloped)
  {
    myFrom = myRegs;
    myTo = settle(s.target, s.target);
    myCold = myColdNext = false;
    mySlide = SZT(EFFECT_JOIN_MS * SpeakJetSynth::RATE / 1000.0);
    myLive = true;
    myRunMs = 0.0;
    return;
  }
  if(!myLive)
  {
    myTo = settle(s.target, s.target);
    myFrom = myTo;
    myCold = myColdNext;
    myColdNext = false;
    // (its own noise with it, unless a noise before carries over), and after
    // a voiceless fricative as from silence; out of a closure a voiced
    // fricative rises the same way; a held bar or a final stop does not
    const bool fromSilence = myCold ||
      (myLastKind == Kind::Noise && voicelessFricative(myLastSound));
    const bool rises = (fromSilence && !holdsBar(s.code) && !velarBar(s.code) &&
                        !finalStop(s.code)) ||
                       (myLastKind == Kind::Closure && s.code >= 165 && s.code <= 169);
    if(rises)
      for(size_t k = 0; k < 5; ++k)
        myFrom.volume[k] = 0.0;
    // A stop's noise carries on under the voicing; a voiceless fricative's
    // registers jump to the voicing's
    const bool carries = myLastKind == Kind::Noise && !voicelessFricative(myLastSound);
    if(carries)
    {
      for(size_t k = 3; k < 5; ++k)
      {
        myFrom.hz[k] = myRegs.hz[k];
        myFrom.volume[k] = myRegs.volume[k];
      }
      myFrom.distortion = myRegs.distortion;
    }
    // After a voiceless sound whose release is measured, the formants start
    // there and glide in at the ordinary rate, on their own slide; past a
    // stop's release they have been gliding since, out of hearing
    const auto release = std::ranges::find(RELEASES, myLastSound, &Release::code);
    if(myLastKind != Kind::Voiced && release != RELEASES.end())
    {
      const Registers at = registersFor(State{release->hz}, -1, myBend);
      double ms = 0.0;
      for(size_t k = 0; k < 3; ++k)
        if(at.hz[k] > 0.0 && myTo.volume[k] > 0.0)
          ms = std::max(ms, std::abs(myTo.hz[k] - at.hz[k]) /
                            (SLEW_HZ_PER_MS[k] * slewScale(s.speed)));
      const double glide = ms * SpeakJetSynth::RATE / 1000.0;
      const double past = std::min(DBL(myPastRelease), glide);
      const double done = glide > 0.0 ? past / glide : 0.0;
      for(size_t k = 0; k < 3; ++k)
        if(at.hz[k] > 0.0 && myTo.volume[k] > 0.0)
          myFrom.hz[k] = at.hz[k] + done * (myTo.hz[k] - at.hz[k]);
      myGlide = std::max(size_t{1}, SZT(glide - past));
    }
    myRegs = myFrom;
    const double slideMs = carries && voicelessStop(myLastSound)
      ? STOP_VOICING_TICKS * TICK_MS[std::min(mySpeed, SpeakJet::MAX_SPEED)]
      : COLD_FADE_MS;
    mySlide = rises || carries ? SZT(slideMs * SpeakJetSynth::RATE / 1000.0) : 1;
    myLive = true;
    myRunMs = 0.0;
    return;
  }

  myFrom = myRegs;
  myTo = settle(s.target, myFrom);
  double ms = 0.0;
  const double scale = slewScale(s.speed);
  for(size_t k = 0; k < 3; ++k)
  {
    if(myFrom.volume[k] <= 0.0)
      myFrom.hz[k] = myTo.hz[k];
    ms = std::max(ms, std::abs(myTo.hz[k] - myFrom.hz[k]) / (SLEW_HZ_PER_MS[k] * scale));
  }

  // After a final stop's bar the next sound's silent formants start at its
  // release, gliding in on their own slide at that sound's timing
  const auto release = std::ranges::find(RELEASES, myLastSound, &Release::code);
  if(finalStop(myLastSound) && s.code != myLastSound && release != RELEASES.end())
  {
    const Registers at = registersFor(State{release->hz}, -1, myBend);
    double glideMs = 0.0;
    for(size_t k = 0; k < 3; ++k)
    {
      if(myFrom.volume[k] <= 0.0 && at.hz[k] > 0.0)
        myFrom.hz[k] = at.hz[k];
      glideMs = std::max(glideMs, std::abs(myTo.hz[k] - myFrom.hz[k]) * s.timing /
                                  SLEW_HZ_PER_MS[k]);
    }
    myGlide = std::max(size_t{1}, SZT(glideMs * SpeakJetSynth::RATE / 1000.0));
  }

  // The pitch moves on the same slide, at its own rate per speech tick
  if(myF0From > 0.0)
    ms = std::max(ms, std::abs(voiceHz(s.pitch) - myF0From) / PITCH_SLEW_HZ_PER_TICK *
                      TICK_MS[SpeakJet::INITIAL_SPEED] / scale);

  // A silent noise oscillator takes its new setting at once
  for(size_t k = 3; k < 5; ++k)
    if(myFrom.volume[k] <= 0.0)
      myFrom.hz[k] = myTo.hz[k];
  if(myFrom.volume[3] <= 0.0 && myFrom.volume[4] <= 0.0)
    myFrom.distortion = myTo.distortion;
  mySlide = s.jump ? 1 : std::max({size_t{1}, SZT(ms * SpeakJetSynth::RATE / 1000.0), s.span});
  myJumpWait = s.jump;
}

// - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - -
double SpeakJetMSA::next()
{
  if(myHold)
    return held();

  // A run of voicing ends faded, and silence follows
  if(mySegments.empty())
  {
    rest();
    return 0.0;
  }

  if(myJoin.open)
    join();
  if(myPos == 0)
  {
    // A cut times itself from where the sound began
    const int code = mySegments.front().code;
    if(mySoundDone || code != mySoundCode)
    {
      mySoundCode = code;
      mySoundPos = 0;
    }
    mySoundDone = false;
    begin();
  }
  const Segment& s = mySegments.front();
  ++mySoundPos;

  // The pitch moves with the formants over a voiced slide, elsewhere at once;
  // speech counts whole ticks, an effect keeps the table
  const double want = s.kind == Kind::Effect ? pitchHz(s.pitch) : voiceHz(s.pitch);
  myF0 = s.kind == Kind::Voiced && myF0From > 0.0
       ? myF0From + std::min(1.0, DBL(myPos) / DBL(mySlide)) * (want - myF0From) : want;

  double y = 0.0;
  if(s.kind == Kind::Voiced)
  {
    // From nothing, voicing's pitch rises into place
    const double f0 = myF0 * (myCold ? COLD_GLIDE_FROM + (1.0 - COLD_GLIDE_FROM) *
                                       std::min(1.0, myRunMs / COLD_GLIDE_MS) : 1.0);

    // The registers on their slide; a stop's jump waits for the next period
    if(myJumpWait && (!mySounding || mySynth.startsPeriod(f0)))
      myJumpWait = false;
    const double p = myJumpWait ? 0.0 : std::min(1.0, DBL(myPos) / DBL(mySlide));
    const double g = myGlide > 0 ? std::min(1.0, DBL(myPos) / DBL(myGlide)) : p;
    for(size_t k = 0; k < 5; ++k)
    {
      myRegs.hz[k] = myFrom.hz[k] + (k < 3 ? g : p) * (myTo.hz[k] - myFrom.hz[k]);
      myRegs.volume[k] = myFrom.volume[k] + p * (myTo.volume[k] - myFrom.volume[k]);
    }
    myRegs.distortion = myFrom.distortion + p * (myTo.distortion - myFrom.distortion);
    myRegs.noiseHalf = myTo.noiseHalf;
    myRegs.enveloped = true;

    // A run ends faded, the chip having read ahead to see it end
    double ending = 1.0;
    // (a vowel, nasal or liquid in steps; JH and the stops plainly, sooner)
    const bool stepped = s.code <= LAST_STEPPED;
    const auto fadeLength = SZT((s.code == JH ? JH_END_MS : stepped ? END_FADE_MS : STOP_END_MS) *
                                SpeakJetSynth::RATE / 1000.0);
    const auto leadLength = std::max(fadeLength,
        SZT(END_LEAD_MS * s.timing * SpeakJetSynth::RATE / 1000.0));
    // (a sound too short to look ahead from is judged as it fades)
    // (the fade runs to the sound's end, over as many segments as it takes)
    const size_t tail = lastOfSound();
    size_t left = s.samples - myPos;
    for(size_t i = 1; i <= tail && tail < mySegments.size(); ++i)
      left += mySegments[i].samples;
    const bool looks = left + myPos >= leadLength + SZT(END_JUDGE_MS * SpeakJetSynth::RATE / 1000.0);
    const auto period = SZT(SpeakJetSynth::RATE / std::max(1.0, f0));
    if(tail < mySegments.size() && left < (looks ? leadLength : fadeLength + (stepped ? period : 0)))
    {
      // (too short to look ahead from, it carries on if a sound comes in time)
      if(!myEndKnown || (!looks && myEnds))
      {
        myEnds = !runsOn();
        myEndKnown = true;
        myEndFalls = myEnds && !voicedNext();
        const Next ahead = myLookahead();
        myStarved = looks && myEnds && mySegments.size() == tail + 1 && ahead.code < 0 &&
                    !ahead.pause;

        // Let end for want of a sound, it takes no join from one arriving late
        if(myStarved)
          myJoin = {};
      }
      // A vowel's fade steps down a period at a time, as the chip's last
      // pulses do
      if(myEnds && !stepped && left < fadeLength)
        ending = DBL(left) / DBL(fadeLength);
      else if(myEnds && stepped && (!mySounding || mySynth.startsPeriod(f0)))
      {
        const size_t steps = std::max(size_t{1}, (fadeLength + period / 2) / period);
        const size_t periodsLeft = std::max(size_t{1}, (left + period / 2) / period);
        myEndStep = periodsLeft <= steps ? steps - periodsLeft + 1 : 0;
        myEndSteps = steps;
      }
    }
    else
      myEndStep = 0;
    if(myEndStep > 0)
      ending = 1.0 - DBL(myEndStep) / (DBL(myEndSteps) + 0.25);
    const double fall = myEndFalls && myEndStep > 0 ? END_FALL_TO : 1.0;
    myRegs.envelopeHz = f0 * fall;
    myRegs.master = s.master * ending;
    y = synth(myRegs) * SpeakJetTables::SPEECH_GAIN;
    myRunMs += 1000.0 / SpeakJetSynth::RATE;
  }
  else
  {
    myLive = false;
    const double pos = DBL(myPos), length = DBL(s.samples);
    if(s.kind == Kind::Noise)
    {
      // It ramps in and out, but where it hands over to voicing or to noise
      const double ramp = NOISE_RAMP_MS * SpeakJetSynth::RATE / 1000.0;
      const double fade = noiseEndMs(s.code) * SpeakJetSynth::RATE / 1000.0;
      const double in = myNoiseRunsFrom ? 1.0 : std::min(1.0, (pos + 1.0) / ramp);
      if(!myEndKnown && length - pos < fade)
      {
        myEnds = !noiseRunsOn() && !(voicelessFricative(s.code) && voicingFollows());
        myEndKnown = true;
      }
      const double out = s.handsOver || fade <= 0.0 || (myEndKnown && !myEnds) ? 1.0
                       : std::min(1.0, (length - pos) / fade);
      // Its volumes and distortion slide to their end a step a tick, and hold
      const NoiseRegisters& noise = NOISE_REGISTERS[SZT(s.code - SpeakJet::FIRST_SOUND)];
      if(noise.ticks > 0)
      {
        const double tickSamples = TICK_MS[std::min(s.speed, SpeakJet::MAX_SPEED)] *
                                   SpeakJetSynth::RATE / 1000.0;
        const double p = std::min(std::floor(pos / tickSamples), DBL(noise.ticks)) / DBL(noise.ticks);
        const auto slide = [p](uInt8 from, uInt8 to) {
          return std::round(DBL(from) + p * (DBL(to) - DBL(from)));
        };
        myRegs.volume[3] = slide(noise.volume4, noise.volume4End);
        myRegs.volume[4] = slide(noise.volume5, noise.volume5End);
        myRegs.distortion = slide(noise.distortion, noise.distortionEnd);
      }
      myRegs.envelopeHz = myF0;
      myRegs.master = s.master * in * out;
      y = synth(myRegs) * SpeakJetTables::SPEECH_GAIN;
    }
    else if(s.kind == Kind::Effect)
    {
      // The program a step each tick, its last frame on the plain tick; while
      // enveloped, at the Pitch and its offset, a grain keeps its registers
      const Effect& fx = EFFECTS[SZT(s.code - SpeakJet::LAST_ALLOPHONE - 1)];
      const double head = DBL(fx.lastFrame) * s.tick;
      const double tick = pos < head ? std::floor(pos / s.tick)
                        : DBL(fx.lastFrame) + std::floor((pos - head) / s.lastTick);
      double envelope = 0.0;
      const Registers r = effectRegisters(fx, tick, s.bend, envelope);
      const double f0 = myF0 + envelope;
      if(!r.enveloped || !myRegs.enveloped || mySynth.startsPeriod(f0))
        myRegs = r;
      myRegs.envelopeHz = f0;
      myRegs.master = s.master;
      y = synth(myRegs) * SpeakJetTables::SPEECH_GAIN;
    }
    else if(s.kind == Kind::Thump)
    {
      // Oscillator 1 a plain sine at the measured frequency under the code's
      // level curve, beside the code's noise
      myRegs = s.target;
      myRegs.enveloped = false;
      myRegs.hz[0] = THUMP_HZ / CLOCK;
      myRegs.volume[0] = THUMP_LEVEL * PLAIN_VOLUME * std::sin(BSPF::PI_d * pos / length);
      myRegs.envelopeHz = myF0;
      myRegs.master = s.master;
      y = synth(myRegs) * SpeakJetTables::SPEECH_GAIN;
    }
    else
      y = still() * SpeakJetTables::SPEECH_GAIN;
  }

  // No new period starts past a cut, but the one in progress decays
  const bool rings = s.ringsOut && myRegs.enveloped && mySounding &&
                     !mySynth.startsPeriod(myRegs.envelopeHz);
  if(++myPos >= s.samples && !rings)
  {
    // Past the sound's end, its join can no longer open
    if(mySegments.size() == myJoin.after + 1)
      myJoin.open = false;
    if(s.kind == Kind::Voiced && s.last && myEndKnown && myEnds)
      myLive = false;
    myLastKind = s.kind;
    myLastSound = s.code;
    const auto departs = SZT(RELEASE_DEPART_TICKS * TICK_MS[std::min(s.speed, SpeakJet::MAX_SPEED)] *
                             SpeakJetSynth::RATE / 1000.0);
    myPastRelease = s.kind == Kind::Thump && s.samples > departs ? s.samples - departs : 0;
    mySoundDone = s.last;
    mySegments.pop_front();
    myPos = 0;
  }
  return y;
}
