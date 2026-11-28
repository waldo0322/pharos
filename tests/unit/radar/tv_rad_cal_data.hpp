// SPDX-License-Identifier: MIT
// CH06 6.8 calibrated conversion for the reference antenna. Angles are in radians,
// ratios are dimensionless and slopes are in inverse radians.
#pragma once
#include <array>
namespace tvcal {
// x_p, eta(x_p; x_p), slope at x_p, x_lo (eta = -2), slope at x_lo, x_hi (eta = +2), slope at x_hi
struct Pointing { double xp, eta0, slope0, x_lo, slope_lo, x_hi, slope_hi; };
inline constexpr std::array<Pointing, 8> kPointings{{
    {0x0.0p+0, 0x0.0p+0, 0x1.672a559e42f3fp+5, -0x1.157d777839625p-5, 0x1.bdafef47db658p+6, 0x1.157d777839625p-5, 0x1.bdafef47db658p+6},  // 0 deg
    {0x1.657184ae74487p-2, 0x1.192f310032cdap-9, 0x1.5180c3bdfb344p+5, 0x1.40b7c96000199p-2, 0x1.a84199868d233p+6, 0x1.8a8ca51c5ae57p-2, 0x1.9d418087a0aa0p+6},  // 20 deg
    {0x1.657184ae74487p-1, 0x1.8d942a6a93c84p-8, 0x1.1320e5279d4adp+5, 0x1.4f1e76188c43fp-1, 0x1.61d08bfa1fb42p+6, 0x1.7c6dd7f7e3105p-1, 0x1.486f14838dba3p+6},  // 40 deg
    {0x1.0c152382d7365p+0, 0x1.3a4a4db8b1565p-6, 0x1.6723402d2bfb8p+4, 0x1.f6e599b96a459p-1, 0x1.ef595b8cdada1p+5, 0x1.1e58b9c6d5eb3p+0, 0x1.85e71430ed04cp+5},  // 60 deg
    {0x1.0c15238722b95p+0, 0x1.3a4a4dcdffabcp-6, 0x1.67234022bc3a5p+4, 0x1.f6e599c11feb3p-1, 0x1.ef595b81b211bp+5, 0x1.1e58b9cbbb99ap+0, 0x1.85e7142195e34p+5},  // FOV edge 60 deg + 1e-9 rad
    {-0x1.0c152382d7365p+0, -0x1.3a4a4db8b1565p-6, 0x1.6723402d2bfb8p+4, -0x1.1e58b9c6d5eb3p+0, 0x1.85e71430ed04cp+5, -0x1.f6e599b96a459p-1, 0x1.ef595b8cdada1p+5},  // -60 deg
    {-0x1.0c15238722b95p+0, -0x1.3a4a4dcdffabcp-6, 0x1.67234022bc3a5p+4, -0x1.1e58b9cbbb99ap+0, 0x1.85e7142195e34p+5, -0x1.f6e599c11feb3p-1, 0x1.ef595b81b211bp+5},  // -(60 deg + 1e-9 rad)
    {0x1.1e60fc9b5a144p+0, 0x1.ab8e7c1d18647p-6, 0x1.39cd91ae10ebbp+4, 0x1.0b9866ec802b3p+0, 0x1.bfa915c93b207p+5, 0x1.33bdc6e4bf5a2p+0, 0x1.419a04d3b2b6fp+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg)
}};
// x_p, eta_hat, x_m, kappa (d eta / dx at x_m; the edge slope for |eta_hat| >= 2)
struct Conversion { double xp, eta_hat, xm, kappa; };
inline constexpr std::array<Conversion, 80> kConversions{{
    {0x0.0p+0, -0x1.8000000000000p+1, -0x1.5f03341474a58p-5, 0x1.bdafef47db658p+6},  // 0 deg, eta_hat -3.0
    {0x0.0p+0, -0x1.0000000000000p+1, -0x1.157d777839625p-5, 0x1.bdafef47db658p+6},  // 0 deg, eta_hat -2.0
    {0x0.0p+0, -0x1.8000000000000p+0, -0x1.d0dac885aa6eep-6, 0x1.2fc5c82595b11p+6},  // 0 deg, eta_hat -1.5
    {0x0.0p+0, -0x1.0000000000000p-1, -0x1.6600da3733e69p-7, 0x1.7ca2f0a0f1d2bp+5},  // 0 deg, eta_hat -0.5
    {0x0.0p+0, 0x0.0p+0, 0x1.157d777839625p-118, 0x1.672a559e42f3fp+5},  // 0 deg, eta_hat 0.0
    {0x0.0p+0, 0x1.0000000000000p-2, 0x1.6b2eb139d47f5p-8, 0x1.6c66fd2651ec9p+5},  // 0 deg, eta_hat 0.25
    {0x0.0p+0, 0x1.0000000000000p+0, 0x1.52750b46140cfp-6, 0x1.c5d7cea842870p+5},  // 0 deg, eta_hat 1.0
    {0x0.0p+0, 0x1.e666666666666p+0, 0x1.0dd3d8eaae491p-5, 0x1.9aad23258fc49p+6},  // 0 deg, eta_hat 1.9
    {0x0.0p+0, 0x1.0000000000000p+1, 0x1.157d777839625p-5, 0x1.bdafef47db658p+6},  // 0 deg, eta_hat 2.0
    {0x0.0p+0, 0x1.4000000000000p+1, 0x1.3a4055c65703fp-5, 0x1.bdafef47db658p+6},  // 0 deg, eta_hat 2.5
    {0x1.657184ae74487p-2, -0x1.8000000000000p+1, 0x1.3710394686835p-2, 0x1.a84199868d233p+6},  // 20 deg, eta_hat -3.0
    {0x1.657184ae74487p-2, -0x1.0000000000000p+1, 0x1.40b7c96000199p-2, 0x1.a84199868d233p+6},  // 20 deg, eta_hat -2.0
    {0x1.657184ae74487p-2, -0x1.8000000000000p+0, 0x1.46a4348b80c7ep-2, 0x1.2091566d36005p+6},  // 20 deg, eta_hat -1.5
    {0x1.657184ae74487p-2, -0x1.0000000000000p-1, 0x1.5982ce018dba6p-2, 0x1.67319a13e6b52p+5},  // 20 deg, eta_hat -0.5
    {0x1.657184ae74487p-2, 0x0.0p+0, 0x1.656430344f1bbp-2, 0x1.5182458057975p+5},  // 20 deg, eta_hat 0.0
    {0x1.657184ae74487p-2, 0x1.0000000000000p-2, 0x1.6b6fcbe699f5dp-2, 0x1.55b1a044df7bcp+5},  // 20 deg, eta_hat 0.25
    {0x1.657184ae74487p-2, 0x1.0000000000000p+0, 0x1.7bfe42ab90129p-2, 0x1.a70af0db084e5p+5},  // 20 deg, eta_hat 1.0
    {0x1.657184ae74487p-2, 0x1.e666666666666p+0, 0x1.89843fd6f30cap-2, 0x1.7cef95fa9788dp+6},  // 20 deg, eta_hat 1.9
    {0x1.657184ae74487p-2, 0x1.0000000000000p+1, 0x1.8a8ca51c5ae57p-2, 0x1.9d418087a0aa0p+6},  // 20 deg, eta_hat 2.0
    {0x1.657184ae74487p-2, 0x1.4000000000000p+1, 0x1.8f81524a43b91p-2, 0x1.9d418087a0aa0p+6},  // 20 deg, eta_hat 2.5
    {0x1.657184ae74487p-1, -0x1.8000000000000p+1, 0x1.4954a55615714p-1, 0x1.61d08bfa1fb42p+6},  // 40 deg, eta_hat -3.0
    {0x1.657184ae74487p-1, -0x1.0000000000000p+1, 0x1.4f1e76188c43fp-1, 0x1.61d08bfa1fb42p+6},  // 40 deg, eta_hat -2.0
    {0x1.657184ae74487p-1, -0x1.8000000000000p+0, 0x1.52ad370712670p-1, 0x1.dfa02524e7284p+5},  // 40 deg, eta_hat -1.5
    {0x1.657184ae74487p-1, -0x1.0000000000000p-1, 0x1.5e18462b8a9d4p-1, 0x1.271384b93cefap+5},  // 40 deg, eta_hat -0.5
    {0x1.657184ae74487p-1, 0x0.0p+0, 0x1.655a6618ad5cfp-1, 0x1.132ab7cb13da7p+5},  // 40 deg, eta_hat 0.0
    {0x1.657184ae74487p-1, 0x1.0000000000000p-2, 0x1.6911648cebef3p-1, 0x1.157a52ec4a10dp+5},  // 40 deg, eta_hat 0.25
    {0x1.657184ae74487p-1, 0x1.0000000000000p+0, 0x1.7351a3b9c80dap-1, 0x1.53b5288ea61a8p+5},  // 40 deg, eta_hat 1.0
    {0x1.657184ae74487p-1, 0x1.e666666666666p+0, 0x1.7bc79112b3e4ap-1, 0x1.2ef9a8a3c3097p+6},  // 40 deg, eta_hat 1.9
    {0x1.657184ae74487p-1, 0x1.0000000000000p+1, 0x1.7c6dd7f7e3105p-1, 0x1.486f14838dba3p+6},  // 40 deg, eta_hat 2.0
    {0x1.657184ae74487p-1, 0x1.4000000000000p+1, 0x1.7f8c01dbb1babp-1, 0x1.486f14838dba3p+6},  // 40 deg, eta_hat 2.5
    {0x1.0c152382d7365p+0, -0x1.8000000000000p+1, 0x1.eea0c201d3e3fp-1, 0x1.ef595b8cdada1p+5},  // 60 deg, eta_hat -3.0
    {0x1.0c152382d7365p+0, -0x1.0000000000000p+1, 0x1.f6e599b96a459p-1, 0x1.ef595b8cdada1p+5},  // 60 deg, eta_hat -2.0
    {0x1.0c152382d7365p+0, -0x1.8000000000000p+0, 0x1.fc01095c92b99p-1, 0x1.4c74017d1d387p+5},  // 60 deg, eta_hat -1.5
    {0x1.0c152382d7365p+0, -0x1.0000000000000p-1, 0x1.0660fd1d93f36p+0, 0x1.8b361bce2136ap+4},  // 60 deg, eta_hat -0.5
    {0x1.0c152382d7365p+0, 0x0.0p+0, 0x1.0bdd2b3fc2717p+0, 0x1.67a35c4ef5196p+4},  // 60 deg, eta_hat 0.0
    {0x1.0c152382d7365p+0, 0x1.0000000000000p-2, 0x1.0eb9a9c487f91p+0, 0x1.65d1ee42bbef6p+4},  // 60 deg, eta_hat 0.25
    {0x1.0c152382d7365p+0, 0x1.0000000000000p+0, 0x1.16d5c4535cb4ap+0, 0x1.a48bb74ef32aap+4},  // 60 deg, eta_hat 1.0
    {0x1.0c152382d7365p+0, 0x1.e666666666666p+0, 0x1.1dcce3068d135p+0, 0x1.68d4f21f4544fp+5},  // 60 deg, eta_hat 1.9
    {0x1.0c152382d7365p+0, 0x1.0000000000000p+1, 0x1.1e58b9c6d5eb3p+0, 0x1.85e71430ed04cp+5},  // 60 deg, eta_hat 2.0
    {0x1.0c152382d7365p+0, 0x1.4000000000000p+1, 0x1.20f90ebfcae0bp+0, 0x1.85e71430ed04cp+5},  // 60 deg, eta_hat 2.5
    {0x1.0c15238722b95p+0, -0x1.8000000000000p+1, 0x1.eea0c20959d94p-1, 0x1.ef595b81b211bp+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat -3.0
    {0x1.0c15238722b95p+0, -0x1.0000000000000p+1, 0x1.f6e599c11feb3p-1, 0x1.ef595b81b211bp+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat -2.0
    {0x1.0c15238722b95p+0, -0x1.8000000000000p+0, 0x1.fc01096466618p-1, 0x1.4c74017556fbdp+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat -1.5
    {0x1.0c15238722b95p+0, -0x1.0000000000000p-1, 0x1.0660fd21b3313p+0, 0x1.8b361bc3a68d6p+4},  // FOV edge 60 deg + 1e-9 rad, eta_hat -0.5
    {0x1.0c15238722b95p+0, 0x0.0p+0, 0x1.0bdd2b44088a1p+0, 0x1.67a35c4492f9fp+4},  // FOV edge 60 deg + 1e-9 rad, eta_hat 0.0
    {0x1.0c15238722b95p+0, 0x1.0000000000000p-2, 0x1.0eb9a9c8e3b44p+0, 0x1.65d1ee37ec303p+4},  // FOV edge 60 deg + 1e-9 rad, eta_hat 0.25
    {0x1.0c15238722b95p+0, 0x1.0000000000000p+0, 0x1.16d5c457fb815p+0, 0x1.a48bb7406dd2bp+4},  // FOV edge 60 deg + 1e-9 rad, eta_hat 1.0
    {0x1.0c15238722b95p+0, 0x1.e666666666666p+0, 0x1.1dcce30b6d482p+0, 0x1.68d4f211363e1p+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat 1.9
    {0x1.0c15238722b95p+0, 0x1.0000000000000p+1, 0x1.1e58b9cbbb99ap+0, 0x1.85e7142195e34p+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat 2.0
    {0x1.0c15238722b95p+0, 0x1.4000000000000p+1, 0x1.20f90ec4cb02fp+0, 0x1.85e7142195e34p+5},  // FOV edge 60 deg + 1e-9 rad, eta_hat 2.5
    {-0x1.0c152382d7365p+0, -0x1.8000000000000p+1, -0x1.239963b8bfd64p+0, 0x1.85e71430ed04cp+5},  // -60 deg, eta_hat -3.0
    {-0x1.0c152382d7365p+0, -0x1.0000000000000p+1, -0x1.1e58b9c6d5eb3p+0, 0x1.85e71430ed04cp+5},  // -60 deg, eta_hat -2.0
    {-0x1.0c152382d7365p+0, -0x1.8000000000000p+0, -0x1.1b2ad0b3e2ee8p+0, 0x1.106fc0fcd9ccap+5},  // -60 deg, eta_hat -1.5
    {-0x1.0c152382d7365p+0, -0x1.0000000000000p-1, -0x1.118f68a0bd7a2p+0, 0x1.6e6d454d370d2p+4},  // -60 deg, eta_hat -0.5
    {-0x1.0c152382d7365p+0, 0x0.0p+0, -0x1.0bdd2b3fc2717p+0, 0x1.67a35c4ef5196p+4},  // -60 deg, eta_hat 0.0
    {-0x1.0c152382d7365p+0, 0x1.0000000000000p-2, -0x1.090e8fe96f934p+0, 0x1.73c97fecfbe88p+4},  // -60 deg, eta_hat 0.25
    {-0x1.0c152382d7365p+0, 0x1.0000000000000p+0, -0x1.01a6e13b8df12p+0, 0x1.e59cfece933eep+4},  // -60 deg, eta_hat 1.0
    {-0x1.0c152382d7365p+0, 0x1.e666666666666p+0, -0x1.f7c28130e5ccbp-1, 0x1.c7427a62a5127p+5},  // -60 deg, eta_hat 1.9
    {-0x1.0c152382d7365p+0, 0x1.0000000000000p+1, -0x1.f6e599b96a459p-1, 0x1.ef595b8cdada1p+5},  // -60 deg, eta_hat 2.0
    {-0x1.0c152382d7365p+0, 0x1.4000000000000p+1, -0x1.f2c32ddd9f14cp-1, 0x1.ef595b8cdada1p+5},  // -60 deg, eta_hat 2.5
    {-0x1.0c15238722b95p+0, -0x1.8000000000000p+1, -0x1.239963bdda6c4p+0, 0x1.85e7142195e34p+5},  // -(60 deg + 1e-9 rad), eta_hat -3.0
    {-0x1.0c15238722b95p+0, -0x1.0000000000000p+1, -0x1.1e58b9cbbb99ap+0, 0x1.85e7142195e34p+5},  // -(60 deg + 1e-9 rad), eta_hat -2.0
    {-0x1.0c15238722b95p+0, -0x1.8000000000000p+0, -0x1.1b2ad0b8a97a3p+0, 0x1.106fc0f2b7b57p+5},  // -(60 deg + 1e-9 rad), eta_hat -1.5
    {-0x1.0c15238722b95p+0, -0x1.0000000000000p-1, -0x1.118f68a52fa55p+0, 0x1.6e6d45419fbbfp+4},  // -(60 deg + 1e-9 rad), eta_hat -0.5
    {-0x1.0c15238722b95p+0, 0x0.0p+0, -0x1.0bdd2b44088a1p+0, 0x1.67a35c4492f9fp+4},  // -(60 deg + 1e-9 rad), eta_hat 0.0
    {-0x1.0c15238722b95p+0, 0x1.0000000000000p-2, -0x1.090e8feda15fbp+0, 0x1.73c97fe2b5fbdp+4},  // -(60 deg + 1e-9 rad), eta_hat 0.25
    {-0x1.0c15238722b95p+0, 0x1.0000000000000p+0, -0x1.01a6e13f8e388p+0, 0x1.e59cfec296500p+4},  // -(60 deg + 1e-9 rad), eta_hat 1.0
    {-0x1.0c15238722b95p+0, 0x1.e666666666666p+0, -0x1.f7c28138a0705p-1, 0x1.c7427a5853007p+5},  // -(60 deg + 1e-9 rad), eta_hat 1.9
    {-0x1.0c15238722b95p+0, 0x1.0000000000000p+1, -0x1.f6e599c11feb3p-1, 0x1.ef595b81b211bp+5},  // -(60 deg + 1e-9 rad), eta_hat 2.0
    {-0x1.0c15238722b95p+0, 0x1.4000000000000p+1, -0x1.f2c32de53ce24p-1, 0x1.ef595b81b211bp+5},  // -(60 deg + 1e-9 rad), eta_hat 2.5
    {0x1.1e60fc9b5a144p+0, -0x1.8000000000000p+1, 0x1.07053a90d7152p+0, 0x1.bfa915c93b207p+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat -3.0
    {0x1.1e60fc9b5a144p+0, -0x1.0000000000000p+1, 0x1.0b9866ec802b3p+0, 0x1.bfa915c93b207p+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat -2.0
    {0x1.1e60fc9b5a144p+0, -0x1.8000000000000p+0, 0x1.0e6d4ab8cdb41p+0, 0x1.2b2a5f1efc001p+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat -1.5
    {0x1.1e60fc9b5a144p+0, -0x1.0000000000000p-1, 0x1.17ced60c50d70p+0, 0x1.5e050b7e6f17fp+4},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat -0.5
    {0x1.1e60fc9b5a144p+0, 0x0.0p+0, 0x1.1e09e58d0a162p+0, 0x1.3a9c93c2df24cp+4},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 0.0
    {0x1.1e60fc9b5a144p+0, 0x1.0000000000000p-2, 0x1.2152316ebc3a4p+0, 0x1.36c91ea400280p+4},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 0.25
    {0x1.1e60fc9b5a144p+0, 0x1.0000000000000p+0, 0x1.2ac3f90ea6078p+0, 0x1.64b27f72bfa19p+4},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 1.0
    {0x1.1e60fc9b5a144p+0, 0x1.e666666666666p+0, 0x1.33146ebed46d6p+0, 0x1.2a4cfc573a4c3p+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 1.9
    {0x1.1e60fc9b5a144p+0, 0x1.0000000000000p+1, 0x1.33bdc6e4bf5a2p+0, 0x1.419a04d3b2b6fp+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 2.0
    {0x1.1e60fc9b5a144p+0, 0x1.4000000000000p+1, 0x1.36ece5ac37599p+0, 0x1.419a04d3b2b6fp+5},  // UV-EXACT v axis maximum asin v(60 deg, 75 deg), eta_hat 2.5
}};
}  // namespace tvcal
