#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include "sim/retailweapon.h"
#include "sim/retailmotion.h"
#include "sim/detmath.h"

namespace ta {
// Native weapon speed after fixed-point conversion and substep truncation.
inline int32_t retailAimSpeed(float speed) {
    const int32_t raw=int32_t(double(speed)*2184.5333333333333);
    if(raw<=0)return 0;
    const int steps=std::max(1,int((uint32_t(raw)+0xfffffu)>>20));
    return (raw/steps)*steps;
}

// 51ab9f..51acaa: lead from the shooter center to the target SweetSpot,
// using all three velocity components and truncating before each fixed multiply.
inline std::array<int32_t,3> retailAimLead(const std::array<int32_t,3>& shooter,
        std::array<int32_t,3> target,const std::array<int32_t,3>& velocity,
        int32_t speed,bool noLead) {
    if(noLead || !speed)return target;
    std::array<int32_t,3> delta{};
    for(size_t axis=0;axis<3;++axis)
        delta[axis]=std::bit_cast<int32_t>(uint32_t(shooter[axis])-uint32_t(target[axis]));
    const double distance=std::sqrt((double(delta[2])*delta[2]+double(delta[1])*delta[1])+double(delta[0])*delta[0]);
    const int32_t rawDistance=distance<=INT32_MAX ? int32_t(distance):INT32_MIN;
    const double duration=double(rawDistance)/speed*65536.0;
    const int32_t ticks=duration>=INT32_MIN && duration<=INT32_MAX ? int32_t(duration):0;
    const int32_t lead=std::bit_cast<int32_t>(uint32_t((int64_t(ticks)*0xcccc)>>16));
    for(size_t axis=0;axis<3;++axis)
        target[axis]=std::bit_cast<int32_t>(uint32_t(target[axis])+uint32_t((int64_t(velocity[axis])*lead)>>16));
    return target;
}

// TotalA.exe 0x48a324..0x48a42a, a veteran's lead (more than 5 kills, no
// cruise, velocity +0x68 nonzero): d = shooter - target, wrapping int32;
// dist = _ftol(sqrt((dx^2 + dy^2) + dz^2)) (0x48a36c..0x48a37a); the flight
// time is the 64-bit (dist << 16) / velocity (0x4e44f0, 0x4e4440), `velocity`
// the weapon's 16.16 px per tick (+0x68, Weapon::velocityFx), cut to its low
// 32 bits and sign-extended (cdq at 0x48a3a4); lead = ticks x 0xcccc >> 16
// (0x4e4400, 0x4e43d0); each axis moves by velocity x lead >> 16.
inline std::array<int32_t,3> taAimLead(const std::array<int32_t,3>& shooter,
        std::array<int32_t,3> target,const std::array<int32_t,3>& velocity,
        int32_t weaponVelocity,bool noLead) {
    if(noLead || !weaponVelocity)return target;
    double sum=0;
    for(size_t axis=0;axis<3;++axis) {
        const double d=double(std::bit_cast<int32_t>(uint32_t(shooter[axis])-uint32_t(target[axis])));
        sum+=d*d;
    }
    const double distance=std::sqrt(sum);
    const int64_t rawDistance=distance<=INT32_MAX ? int64_t(distance):int64_t(INT32_MIN);
    const int32_t ticks=std::bit_cast<int32_t>(uint32_t((rawDistance*65536)/weaponVelocity));
    const int32_t lead=std::bit_cast<int32_t>(uint32_t((int64_t(ticks)*0xcccc)>>16));
    for(size_t axis=0;axis<3;++axis)
        target[axis]=std::bit_cast<int32_t>(uint32_t(target[axis])+uint32_t((int64_t(velocity[axis])*lead)>>16));
    return target;
}

// 52bd10: ballistic elevation shared by simulation and display. Inputs use world units/tick,
// with the native float boundary before the double-precision trajectory solve.
// 0x8000 is the native unreachable/vertical-shot sentinel.
inline uint16_t retailBallisticPitch(float dx,float dy,float dz,float speed,
                                    float gravityScale,bool highArc,int32_t gravity=8155) {
    const double horizontalSquared=double(dx)*dx+double(dz)*dz;
    if(horizontalSquared==0)return 0x8000;
    const double horizontal=std::sqrt(horizontalSquared);
    const double ratio=double(speed)*speed/(double(gravity)/65536.0*gravityScale*horizontal);
    const double discriminant=ratio*ratio-2.0*double(dy)*ratio/horizontal-1.0;
    if(discriminant<0)return 0x8000;
    const double root=std::sqrt(discriminant);
    const double first=detmath::atan(ratio+root),second=detmath::atan(ratio-root);
    const double angle=(highArc ? std::max(first,second):std::min(first,second))*10430.378350470464;
    if(!std::isfinite(angle))return 0;
    return uint16_t(int32_t(angle));
}

// TotalA.exe 0x49a890(d.x, d.y, d.z, weaponvelocity, minbarrelangle), the
// ballistic elevation AimX (0x49e28e), the fire gate (0x49d614) and the range
// gate (0x49ab87) ask for. d = P - T in 16.16, the velocity 16.16 per tick
// (weapon +0x68), the minimum barrel angle a float in radians (+0xc8), gravity
// G+0x14263 (16.16 per tick^2). All in x87 doubles at 53 bits (the CRT's
// _PC_53): h = _hypot(dx, dz) (0x4fb440), then the squared cosines of the two
// launch angles, Q = h^2 (v^2 + g dy +- sqrt(D)) / (2 (dy^2 + h^2)) with
// D = h^4 ((v^2 + 2 g dy) v^2 + g^2 dy^2) - g^2 h^4 (dy^2 + h^2), and each
// angle acos(sqrt(Q) / v) (0x4e67f0; pi/2 when Q <= 0). acos drops the sign:
// a target below at short range is aimed at with the positive angle of the
// same magnitude. The low arc is taken when it is above minbarrelangle and
// at most pi/4; else the high one when it is above minbarrelangle and at most
// pi/4; else 0x8000. The BAM is _ftol(angle * 32768 * (1/pi)) (0x49aa55).
// Checked against the binary by tools/re/ballistic_emu.py (63 cases, equal).
inline uint16_t taBallisticPitch(int32_t dx,int32_t dy,int32_t dz,int32_t velocity,float minAngle,
                                 int32_t gravity) {
    constexpr double kHalfPi=std::bit_cast<double>(0x3ff921fb54442d11ull);     // 0x49a9d9 / 0x4fda78
    constexpr double kQuarterPi=std::bit_cast<double>(0x3fe921fb54442d11ull);  // 0x4fda80
    constexpr double kInvPi=std::bit_cast<double>(0x3fd45f306dc9c889ull);      // 0x4fda90
    const double x=double(dx),z=double(dz),y=double(dy),v=double(velocity),g=double(gravity);
    const double h=std::sqrt(x*x+z*z);
    const double gdy=g*y,v2=v*v,h2=h*h,dy2=y*y,h4=h2*h2;
    const double g2=double(int32_t(uint32_t(gravity)*uint32_t(gravity)));   // imul, fild
    const double r2=dy2+h2;
    const double b=(v2-gdy*-2.0)*v2+dy2*g2;
    const double discriminant=b*h4-h4*g2*r2;
    if(!(discriminant>=0.0))return 0x8000;
    const double root=std::sqrt(discriminant);
    const double n=(v2+gdy)*h2,twoR2=r2+r2;
    const double q1=(root+n)/twoR2,q2=(n-root)/twoR2;
    // acos(c) for c = sqrt(Q)/v in [0, 1]: atan(sqrt((1-c)(1+c)) / c),
    // exact in its subtraction, through detmath.
    const auto arccos=[](double c) {
        if(c>=1.0)return 0.0;
        return detmath::atan(std::sqrt((1.0-c)*(1.0+c))/c);
    };
    const double low=q1>0.0 ? arccos(std::sqrt(q1)/v) : kHalfPi;
    const double high=q2>0.0 ? arccos(std::sqrt(q2)/v) : kHalfPi;
    const double minimum=double(minAngle);
    double angle;
    if(minimum<low && !(low>kQuarterPi))angle=low;
    else if(high>minimum && !(high>kQuarterPi))angle=high;
    else return 0x8000;
    return uint16_t(int32_t(angle*32768.0*kInvPi));
}

// 52bc60, BallisticWeapon::inRange: the deltas are target minus shooter
// ORIGIN (+0x68/+0x6c/+0x70, 16.16), the speed the weapon's per-substep
// velocity times its substep count (retailAimSpeed). No arc (52bd10 returns
// 0x8000) is out of range; otherwise the base test 530580 decides: range 0
// is always in range, else the per-axis high dwords of the squared deltas,
// summed, against range squared (inclusive). No footprint enters it.
inline bool retailBallisticInRange(int32_t dx,int32_t dy,int32_t dz,int32_t speed,
                                   float gravityScale,bool highArc,int32_t gravity,int32_t range) {
    if(retailBallisticPitch(float(dx)/65536.f,float(dy)/65536.f,float(dz)/65536.f,
                            float(speed)/65536.f,gravityScale,highArc,gravity)==0x8000)return false;
    if(!range)return true;
    return ((int64_t(dx)*dx)>>32)+((int64_t(dz)*dz)>>32)<=int64_t(int32_t(uint32_t(range)*uint32_t(range)));
}
}

namespace ta::sim {
// 52fe30's facing request (51b340 -> 4dc0b0) as a native heading: 53612a of
// the unit's origin minus the point its slot aims at, wrapping. The handler's
// vtable +0x14 picks the point: every TA class (Line of Sight, Ballistic,
// Dropped, Guided) answers false (42a6b0) and faces 51aa50's led SweetSpot
// (52ff67); only Kingdoms' melee faced the target's origin.
inline uint16_t retailSlotFacing(const std::array<int32_t,3>& origin,const std::array<int32_t,3>& point) {
    return uint16_t(retailDirection(Fixed::raw(std::bit_cast<int32_t>(uint32_t(origin[0])-uint32_t(point[0]))),
                                    Fixed::raw(std::bit_cast<int32_t>(uint32_t(origin[2])-uint32_t(point[2])))).v);
}

// 52feaa..52fef5: only a ground mover that can pivot (turninplacerate, type
// +0x190) or a HOVERATTACK flyer posts the request; 52fff0 checks the same
// units and holds fire until the body is within max(aimtolerance, 512) of it.
inline bool retailPostsFacing(bool mover,bool canFly,bool hoverAttack,uint16_t turnInPlaceRate) {
    return canFly ? hoverAttack : mover && turnInPlaceRate>0;
}
inline bool retailFacingAligned(uint16_t heading,uint16_t request,uint16_t tolerance) {
    return std::abs(int(std::bit_cast<int16_t>(uint16_t(heading-request))))<=std::max(int(tolerance),512);
}
}
