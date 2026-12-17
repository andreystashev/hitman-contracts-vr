#pragma once
#include <cstring>

namespace PhysicalReload {
enum class Feed { Magazine, Tube, Cylinder, Break, Belt };
enum class Action { Slide, Bolt, Pump, Cylinder, Hinge, Cover, Motor };
enum class Prop { PistolMagazine, CurvedMagazine, BoxMagazine, NarrowMagazine, BeltBox, Cartridge, Shell };
enum class Cue { Eject, Seat, Back, Cycle, Open, Close, Impact, TakeSpare, Count };

struct Profile {
    const char* name;
    Feed feed;
    Action action;
    Prop prop;
    const char* sound;
    float receiverAlong; // Fraction of the distance from game hand socket to muzzle.
    float receiverDown;  // Virtual socket adjustment in metres.
    bool cycleAfterShot=false;
    bool readyOnInsert=false;
    float receiverSide=0.f;
    bool automaticCycle=false;
    unsigned roundsPerGrip=1;
    bool handCyclesAction=true;
};

// Catalogued from the original scene templates. Variants share their model
// family unless the game gives them a distinct receiver or sound bank.
inline constexpr Profile Profiles[]={
    {"Gun_Hardballer",Feed::Magazine,Action::Slide,Prop::PistolMagazine,"HardBaller",0,-.055f},
    {"Gun_DesertEagle",Feed::Magazine,Action::Slide,Prop::PistolMagazine,"DesertEagle",0,-.058f},
    {"Gun_Glock18",Feed::Magazine,Action::Slide,Prop::PistolMagazine,"GlockGK17",0,-.058f},
    {"Gun_SIG-220",Feed::Magazine,Action::Slide,Prop::PistolMagazine,"SG220",-.06f,-.076f},
    {"Gun_CZ-G2000",Feed::Magazine,Action::Slide,Prop::PistolMagazine,"CZ2000",-.08f,-.084f},
    {"Gun_500Magnum",Feed::Cylinder,Action::Cylinder,Prop::Cartridge,"Magnum500",.20f,.045f,false,false,0.f,false,2},
    {"Gun_SawnOffShutgun",Feed::Break,Action::Hinge,Prop::Shell,"Shotgun",.24f,.056f,false,false,0.f,true,2,false},
    {"Smg_UziMicro",Feed::Magazine,Action::Bolt,Prop::NarrowMagazine,"MicroUZI",.05f,-.055f},
    {"Smg_MP5-A3",Feed::Magazine,Action::Bolt,Prop::CurvedMagazine,"MP5",.32f,-.028f},
    {"Smg_RugerMP9",Feed::Magazine,Action::Bolt,Prop::NarrowMagazine,"RugerMP9",.27f,-.025f},
    {"Smg_SteyrAug",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"AUG",-.31f,-.022f},
    {"Rifle_AK47",Feed::Magazine,Action::Bolt,Prop::CurvedMagazine,"AK47",.29f,-.028f},
    {"Rifle_M4A1",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"M4A1",.24f,-.026f},
    {"Rifle_M60",Feed::Belt,Action::Cover,Prop::BeltBox,"M60",.28f,.055f,false,true,0.f,false,1,false},
    {"Rifle_Shotgun",Feed::Break,Action::Hinge,Prop::Shell,"Shotgun",.16f,.048f,false,false,0.f,true,2,false},
    {"Rifle_Spas12",Feed::Tube,Action::Pump,Prop::Shell,"SPAS12",.27f,-.026f,false,false,0.f,true,2,false},
    {"Rifle_Sniper_Dragunov",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"Dragunov",.23f,-.020f},
    {"Rifle_Sniper_Enforcer",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"Enforcer",.16f,-.018f,true},
    {"Rifle_Sniper_PGM",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"PGM",.20f,-.025f,true},
    {"Rifle_Sniper_R93",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"R93",.16f,-.018f,true},
    {"Rifle_Sniper_WaltherWA2000",Feed::Magazine,Action::Bolt,Prop::BoxMagazine,"W2000",-.23f,-.022f},
    {"Spec_MiniGun",Feed::Belt,Action::Motor,Prop::BeltBox,"M60",.19f,-.025f,false,true,.074f}
};

inline const Profile* FindProfile(const char* name) {
    if(!name)return nullptr;
    for(const auto& profile:Profiles) {
        const auto length=std::strlen(profile.name);
        if(!std::strncmp(name,profile.name,length)&&(name[length]=='_'||name[length]==' '||!name[length]))
            return &profile;
    }
    return nullptr;
}
inline constexpr int Magnum500Chambers=5;
inline int FixedFeedCapacity(const Profile* profile) {
    if(!profile)return 0;
    if(profile->feed==Feed::Cylinder)return Magnum500Chambers;
    return profile->feed==Feed::Break?2:0;
}
inline bool Detachable(Feed feed){return feed==Feed::Magazine||feed==Feed::Belt;}
inline bool HasCover(Feed feed){return feed==Feed::Cylinder||feed==Feed::Break||feed==Feed::Belt;}
} // namespace PhysicalReload
