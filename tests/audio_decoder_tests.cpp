#include "orc_weapon_audio_decode.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <cstdint>

static void U16(std::ostream& out, uint16_t x) {
    out.put(static_cast<char>(x & 255)); out.put(static_cast<char>(x >> 8));
}
static void U32(std::ostream& out, uint32_t x) { U16(out, static_cast<uint16_t>(x)); U16(out, static_cast<uint16_t>(x >> 16)); }
static void WriteWave(const std::filesystem::path& path) {
    // Four synthetic stereo samples; no musical or third-party recording data.
    std::ofstream out(path, std::ios::binary|std::ios::trunc);
    out.write("RIFF",4); U32(out,36+16); out.write("WAVEfmt ",8); U32(out,16); U16(out,1); U16(out,2);
    U32(out,44100); U32(out,44100*4); U16(out,4); U16(out,16); out.write("data",4); U32(out,16);
    const int16_t samples[] = {32767,-32768,16384,16384,0,0,-32768,-32768};
    for(auto sample:samples) U16(out, static_cast<uint16_t>(sample));
}
int main() {
    auto path = std::filesystem::temp_directory_path()/"orc-audio-decoder-test.WAV";
    WriteWave(path);
    OrcAudioPcm pcm; std::string err;
    assert(OrcAudioDecodeFile(path.string().c_str(),pcm,&err));
    assert(pcm.channels==1 && pcm.sampleRate==44100 && pcm.samples.size()==4);
    assert(std::abs(pcm.samples[0])<0.0001f && pcm.samples[1]==0.5f && pcm.samples[2]==0.f && pcm.samples[3]==-1.f);
    { std::ofstream out(path,std::ios::binary|std::ios::trunc); out << "not audio"; }
    assert(!OrcAudioDecodeFile(path.string().c_str(),pcm,&err) && pcm.samples.empty() && !err.empty());
    { std::ofstream out(path,std::ios::binary|std::ios::trunc); out.seekp(64*1024*1024); out.put('x'); }
    assert(!OrcAudioDecodeFile(path.string().c_str(),pcm,&err) && err.find("64 MiB")!=std::string::npos);
    std::filesystem::remove(path);
    assert(!OrcAudioDecodeFile(path.string().c_str(),pcm,&err));
    std::cout << "OrcOutFit WAV decoder tests passed\n";
}
