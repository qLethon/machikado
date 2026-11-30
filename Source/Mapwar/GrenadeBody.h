#pragma once
#include "PulseTrail.h"

namespace district {
struct GrenadeRotation {
    Point xyz{};
    float w=1;
    Point rotate(Point v) const {
        const auto t=along({},cross(xyz,v),2.f);
        return along(along(v,t,w),cross(xyz,t),1.f);
    }
    void advance(Point spin,float seconds) {
        const float speed=std::sqrt(dot(spin,spin));
        if (speed<.00001f) return;
        const float halfAngle=.5f*speed*seconds;
        const float c=std::cos(halfAngle);
        const Point axis=along({},spin,std::sin(halfAngle)/speed);
        const auto next=along(along(along({},xyz,c),axis,w),cross(axis,xyz),1.f);
        w=w*c-dot(axis,xyz);
        const float invLength=1.f/std::sqrt(dot(next,next)+w*w);
        xyz=along({},next,invLength);
        w*=invLength;
    }
};

// Recharged Hot Dog, model/weapon/Bullet/Grenade_1.nif. Coordinates are metres.
struct GrenadeBody {
    static constexpr float tip=.17050251f, shoulder=.10161711f, width=.08611088f;
    static constexpr std::array<Point,10> hull{{
        {0,0,-tip},{0,0,tip},{width,0,-shoulder},{-width,0,-shoulder},
        {0,width,-shoulder},{0,-width,-shoulder},{width,0,shoulder},
        {-width,0,shoulder},{0,width,shoulder},{0,-width,shoulder}
    }};
    GrenadeRotation rotation{};
    Point spin{}; // World-space radians per second.
    static constexpr float tick=1.f/120.f;
    float remainder=0;
    void limitSpin() {
        constexpr float maximum=7.f; // NxBodyDesc delegates to the SDK default.
        const float squared=dot(spin,spin);
        if (squared>maximum*maximum) spin=along({},spin,maximum/std::sqrt(squared));
    }

    // Cooked convex-mesh inertia divided by its mass: 65.88135 cm² about
    // each transverse axis and 22.89466 cm² about the long axis.
    Point inverseInertia(Point torque,Point axis) const {
        constexpr float transverse=10000.f/65.88135f, longitudinal=10000.f/22.89466f;
        return along(along({},torque,transverse),axis,dot(axis,torque)*(longitudinal-transverse));
    }
    void rebound(Point& velocity,Point normal,float restitution,float staticFriction,float dynamicFriction) {
        struct Contact {
            Point lever,friction{};
            float separatingSpeed,impulse=0;
        };
        std::array<Contact,hull.size()> contacts{};
        std::array<Point,hull.size()> levers{};
        float lowest=tip;
        for (size_t i=0;i<hull.size();++i) {
            levers[i]=rotation.rotate(hull[i]);
            lowest=std::min(lowest,dot(levers[i],normal));
        }
        int count=0;
        const Point axis=rotation.rotate({0,0,1});
        auto at=[&](Point lever){return along(velocity,cross(spin,lever),1.f);};
        auto effectiveMass=[&](Point lever,Point direction) {
            const Point torque=cross(lever,direction);
            return 1.f/(1.f+dot(torque,inverseInertia(torque,axis)));
        };
        auto push=[&](Point lever,Point impulse) {
            velocity=along(velocity,impulse,1.f);
            spin=along(spin,inverseInertia(cross(lever,impulse),axis),1.f);
        };
        for (Point lever:levers) if (dot(lever,normal)<=lowest+.001f) {
            const float approach=std::max(0.f,-dot(at(lever),normal));
            contacts[count++]={lever,{},restitution*approach};
        }
        // Solve the manifold's normal loads first. Solving them again between
        // friction updates can alternate between full and zero normal load on
        // a slanted edge and fail to separate the body at all.
        for (int iteration=0;iteration<4;++iteration) for (int i=0;i<count;++i) {
            auto& c=contacts[i];
            const float delta=(c.separatingSpeed-dot(at(c.lever),normal))*effectiveMass(c.lever,normal);
            const float accumulated=std::max(0.f,c.impulse+delta);
            push(c.lever,along({},normal,accumulated-c.impulse));
            c.impulse=accumulated;
        }
        for (int iteration=0;iteration<4;++iteration) for (int i=0;i<count;++i) {
            auto& c=contacts[i];
            const auto local=at(c.lever);
            const Point slip=along(local,normal,-dot(local,normal));
            const float speed=std::sqrt(dot(slip,slip));
            if (speed<.00001f) continue;
            const auto tangent=along({},slip,1.f/speed);
            auto friction=along(c.friction,tangent,-speed*effectiveMass(c.lever,tangent));
            const float magnitude=std::sqrt(dot(friction,friction));
            if (magnitude>staticFriction*c.impulse)
                friction=along({},friction,std::min(1.f,dynamicFriction*c.impulse/magnitude));
            push(c.lever,difference(friction,c.friction));
            c.friction=friction;
        }
        limitSpin();
    }
};
}
