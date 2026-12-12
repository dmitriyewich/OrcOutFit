#pragma once

#include "eWeaponType.h"

struct OrcFirstRunWeaponBodyPose {
    eWeaponType weaponType;
    bool secondary;
    int boneId;
    float x, y, z;
    float rxDeg, ryDeg, rzDeg;
    float scale;
};

// First-run INI poses for stock weapon models. Offsets in metres, rotations in degrees.
inline constexpr OrcFirstRunWeaponBodyPose kOrcFirstRunWeaponBodyPoses[] = {
    {WEAPONTYPE_BRASSKNUCKLE,     false,  2, -0.111f,  0.176f,  0.011f,   22.46f,   81.15f,  -23.56f, 0.920f},
    {WEAPONTYPE_GOLFCLUB,         false,  3,  0.229f, -0.124f,  0.018f, -165.29f,  -70.92f, -164.07f, 0.910f},
    {WEAPONTYPE_NIGHTSTICK,       false, 41,  0.193f,  0.002f, -0.053f,   96.32f,   77.91f, -171.39f, 0.870f},
    {WEAPONTYPE_KNIFE,            false, 42, -0.002f, -0.009f, -0.114f,  -94.92f,   74.41f, -160.47f, 0.820f},
    {WEAPONTYPE_BASEBALLBAT,      false,  3,  0.137f, -0.126f, -0.062f, -158.43f,  -70.69f, -157.53f, 0.930f},
    {WEAPONTYPE_SHOVEL,           false,  3,  0.042f, -0.142f,  0.021f, -170.19f,  -74.04f,  -78.08f, 0.860f},
    {WEAPONTYPE_POOLCUE,          false,  3,  0.219f, -0.124f,  0.009f, -156.05f,  -67.48f, -155.66f, 0.770f},
    {WEAPONTYPE_KATANA,           false,  3,  0.170f, -0.125f, -0.001f, -156.65f,  -67.02f, -156.29f, 0.860f},
    {WEAPONTYPE_CHAINSAW,         false,  3,  0.196f, -0.195f,  0.155f,  178.13f,    5.26f, -169.95f, 0.700f},
    {WEAPONTYPE_DILDO1,           false,  2, -0.024f,  0.149f, -0.160f, -149.64f,  -85.27f, -148.13f, 0.680f},
    {WEAPONTYPE_DILDO2,           false,  2, -0.031f,  0.150f, -0.189f, -149.64f,  -85.27f, -148.13f, 0.860f},
    {WEAPONTYPE_VIBE1,            false,  2,  0.014f,  0.145f, -0.194f,  100.07f,  -80.56f,  100.62f, 0.780f},
    {WEAPONTYPE_VIBE2,            false,  2, -0.032f,  0.154f, -0.182f,  129.51f,  -85.53f,  130.54f, 0.860f},
    {WEAPONTYPE_FLOWERS,          false,  3, -0.548f,  0.263f,  0.133f,  172.62f,   76.97f,  150.73f, 0.660f},
    {WEAPONTYPE_CANE,             false,  3,  0.137f, -0.102f, -0.126f,  -23.57f,  -75.49f,  -21.38f, 0.850f},
    {WEAPONTYPE_GRENADE,          false,  2, -0.129f,  0.190f,  0.170f,  131.77f,   78.94f, -132.50f, 0.910f},
    {WEAPONTYPE_TEARGAS,          false,  2, -0.174f,  0.187f,  0.167f,  131.77f,   78.94f, -132.50f, 0.910f},
    {WEAPONTYPE_MOLOTOV,          false,  2, -0.168f,  0.183f,  0.150f,  159.54f,   83.30f, -160.17f, 0.840f},
    {WEAPONTYPE_PISTOL,           false, 51,  0.195f,  0.023f,  0.100f,  -98.62f,   15.91f,   -5.19f, 0.940f},
    {WEAPONTYPE_PISTOL,           true,  41,  0.254f,  0.079f, -0.110f,  107.07f,  -21.48f,    6.64f, 0.940f},
    {WEAPONTYPE_PISTOL_SILENCED,  false, 51,  0.188f,  0.020f,  0.099f,  -98.62f,   15.91f,   -5.19f, 0.910f},
    {WEAPONTYPE_PISTOL_SILENCED,  true,  41,  0.050f, -0.080f, -0.080f,    0.00f,    0.00f,    0.00f, 1.000f},
    {WEAPONTYPE_DESERT_EAGLE,     false, 51,  0.201f, -0.020f,  0.117f, -100.82f,   18.61f,    5.42f, 0.840f},
    {WEAPONTYPE_DESERT_EAGLE,     true,  41,  0.060f, -0.080f, -0.100f,    0.00f,    0.00f,    0.00f, 1.000f},
    {WEAPONTYPE_SHOTGUN,          false,  3, -0.257f,  0.189f,  0.011f,    3.09f,   26.39f,   -3.01f, 0.890f},
    {WEAPONTYPE_SAWNOFF,          false, 51,  0.236f,  0.079f, -0.069f,   -8.47f,   -2.38f,    6.34f, 0.770f},
    {WEAPONTYPE_SAWNOFF,          true,  41,  0.257f,  0.122f,  0.102f, -165.73f,    2.88f,    4.27f, 0.770f},
    {WEAPONTYPE_SPAS12,           false,  3, -0.364f,  0.202f,  0.027f,    3.09f,   26.39f,   -3.01f, 0.920f},
    {WEAPONTYPE_MICRO_UZI,        false,  3, -0.110f,  0.200f, -0.086f,  -38.84f,  -20.22f,  161.28f, 0.810f},
    {WEAPONTYPE_MICRO_UZI,        true,   3, -0.130f,  0.192f,  0.101f,   40.28f,   19.78f, -172.43f, 0.810f},
    {WEAPONTYPE_MP5,              false,  3,  0.032f,  0.161f, -0.313f,    0.10f,   31.65f,  172.89f, 0.790f},
    {WEAPONTYPE_AK47,             false,  3, -0.191f, -0.100f, -0.115f,   -2.23f,  -24.97f,    1.05f, 0.890f},
    {WEAPONTYPE_M4,               false,  3, -0.208f, -0.097f, -0.111f,   -2.22f,  -24.48f,    1.06f, 0.920f},
    {WEAPONTYPE_TEC9,             false,  3, -0.007f,  0.197f, -0.065f,  -35.81f,  -19.51f,  163.17f, 0.800f},
    {WEAPONTYPE_TEC9,             true,   3, -0.057f,  0.238f,  0.054f,   36.27f,   19.15f, -179.63f, 0.800f},
    {WEAPONTYPE_COUNTRYRIFLE,     false,  3, -0.274f, -0.103f, -0.103f,   -1.51f,   15.58f,    3.34f, 0.880f},
    {WEAPONTYPE_SNIPERRIFLE,      false,  3, -0.272f, -0.113f, -0.094f,   -1.49f,   16.60f,    5.45f, 0.870f},
    {WEAPONTYPE_RLAUNCHER,        false,  3, -0.191f, -0.122f,  0.081f,  178.33f,   -6.41f, -179.03f, 0.780f},
    {WEAPONTYPE_RLAUNCHER_HS,     false,  3, -0.215f, -0.138f,  0.092f,  178.36f,   -8.07f, -179.02f, 0.860f},
    {WEAPONTYPE_FTHROWER,         false,  3,  0.215f, -0.130f, -0.035f,  178.35f,   -7.52f, -176.77f, 0.690f},
    {WEAPONTYPE_MINIGUN,          false,  3,  0.223f, -0.133f, -0.023f,  178.32f,   -5.85f,  171.98f, 0.690f},
    {WEAPONTYPE_SATCHEL_CHARGE,   false,  2, -0.021f,  0.242f,  0.205f, -175.92f,   80.86f,  175.11f, 0.580f},
    {WEAPONTYPE_DETONATOR,        false,  2, -0.164f, -0.012f, -0.181f,   89.95f,    2.85f,    3.02f, 0.510f},
    {WEAPONTYPE_SPRAYCAN,         false,  2, -0.172f,  0.182f, -0.047f,   74.46f,   85.29f,  -75.26f, 0.820f},
    {WEAPONTYPE_EXTINGUISHER,     false, 52, -0.205f, -0.115f,  0.097f,  -77.56f,  -44.21f,   -6.05f, 0.590f},
    {WEAPONTYPE_CAMERA,           false,  3,  0.268f,  0.078f, -0.010f, -101.39f,   31.83f,  165.67f, 0.780f},
    {WEAPONTYPE_NIGHTVISION,      false,  5,  0.031f,  0.083f,  0.003f,    3.70f,   -6.05f,  -19.56f, 0.960f},
    {WEAPONTYPE_INFRARED,         false,  5,  0.031f,  0.083f,  0.003f,    3.70f,   -6.05f,  -19.56f, 0.960f},
    {WEAPONTYPE_PARACHUTE,        false,  3,  0.031f, -0.133f, -0.002f,   81.77f,   84.00f,  -81.35f, 0.890f},
};
