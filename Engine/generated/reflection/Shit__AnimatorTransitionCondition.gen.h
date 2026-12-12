#pragma once

#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_AnimatorTransitionCondition() {
    Shit::ReflectType("AnimatorTransitionCondition", sizeof(AnimatorTransitionCondition), "Shit::AnimatorTransitionCondition")
        .Field("parameter",
            &Shit::AnimatorTransitionCondition::parameter, "std::string")
        .Field("type",
            &Shit::AnimatorTransitionCondition::type, "AnimatorConditionType")
        .Field("threshold",
            &Shit::AnimatorTransitionCondition::threshold, "float")
        .Field("boolValue",
            &Shit::AnimatorTransitionCondition::boolValue, "bool")
        .Factory<AnimatorTransitionCondition>()
        .Register<AnimatorTransitionCondition>();
    return true;
}

} // namespace Shit
