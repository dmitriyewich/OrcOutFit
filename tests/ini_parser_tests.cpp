#include "orc_ini_document.h"
#include "orc_ini_held.h"
#include "orc_numeric_parse.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

int main() {
    assert(OrcParseIniFloat(" +1.25 ; comment").value() == 1.25f);
    assert(OrcParseIniFloat("-0.125#comment").value() == -0.125f);
    assert(!OrcParseIniFloat("1.25junk") && !OrcParseIniFloat("nan") && !OrcParseIniFloat("Inf") && !OrcParseIniFloat("1e1000"));
    assert(OrcIniFiniteFloat("bad", 2.f) == 2.f);
    assert(OrcIniBoundedFloat("100.01", 2.f, -100.f, 100.f) == 2.f);
    assert(OrcIniBoundedFloat("-100", 2.f, -100.f, 100.f) == -100.f);
    assert(OrcIniBoundedFloat("1e30", 2.f, -100.f, 100.f) == 2.f);
    assert(OrcParseActivationKey("F12", 0x76) == 0x7B);
    assert(OrcParseActivationKey("f24", 0x76) == 0x87);
    assert(OrcParseActivationKey("7", 0x76) == '7');
    assert(OrcParseActivationKey("255", 0x76) == 255);
    assert(OrcParseActivationKey("234junk", 0x76) == 0x76);
    assert(OrcParseActivationKey("999999999999999999", 0x76) == 0x76);
    assert(OrcIniSafeSectionName("Weapon24.Custom.nick:Example"));
    assert(!OrcIniSafeSectionName("Weapon24.Custom.bad]"));
    assert(!OrcIniSafeSectionName("x\n[Injected"));
    assert(!OrcIniSafeSectionName(std::string(256, 'x')));
    const std::string source = "[Test]\nvalue=999999999999999999999999\nnegative=-99999999999999999999\nempty=\nHeldOffsetX=NaN\nHeldOffsetY=0.25\nHeldOffsetZ=1e30\nHeldScale=-1\nHeldRotationX=90 #comment\nHeldRotationY=1e30\n";
    OrcIniDocument doc;
    assert(doc.LoadFromMemory(source.data(),source.size()));
    assert(doc.GetInt("Test","value",1) == std::numeric_limits<int>::max());
    assert(doc.GetInt("Test","negative",1) == std::numeric_limits<int>::min());
    assert(doc.GetInt("Test","empty",1) == 0);
    assert(doc.GetInt("Test","missing",42) == 42);
    HeldWeaponPoseCfg pose;
    pose.x = 0.125f;
    OrcReadHeldWeaponSectionFromIni(pose,doc,"Test");
    assert(pose.enabled && pose.x == 0.125f && pose.y == 0.25f && pose.scale == 1.f && pose.z == 0.f && pose.ry == 0.f);
    assert(std::abs(pose.rx - kOrcPi/2) < 0.0001f);
    assert(!doc.LoadFromMemory(source.data(), kOrcMaxIniBytes+1));
    assert(!doc.IsLoaded());
    assert(doc.LoadFromMemory(nullptr,0));
    const auto path = std::filesystem::temp_directory_path() / "orcoutfit-ini-parser-test.tmp";
    { std::ofstream out(path,std::ios::binary|std::ios::trunc); out << source; }
    assert(doc.LoadFromFile(path.string().c_str()) && doc.GetInt("Test","empty",1)==0);
    { std::ofstream out(path,std::ios::binary|std::ios::trunc); out.seekp(kOrcMaxIniBytes); out.put('x'); }
    assert(!doc.LoadFromFile(path.string().c_str()));
    std::filesystem::remove(path);
    std::cout << "OrcOutFit INI parser tests passed\n";
}
