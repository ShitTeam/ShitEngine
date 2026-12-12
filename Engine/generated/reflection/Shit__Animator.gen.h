#pragma once

#include <ShitEngine/Animation/Animator.h>
#include <ShitEngine/Reflection/TypeRegistry.h>

namespace Shit {
inline bool Register_Animator() {
    Shit::ReflectType("Animator", sizeof(Animator), "Shit::Animator")
        .Base("Behavior")
        .Field("m_states",
            &Shit::Animator::m_states, "int")
        .Meta(Shit::FieldMeta{.displayName = "States", .tooltip = "状态列表", .readOnly = true, .serializeAlways = true})
        .Field("m_params",
            &Shit::Animator::m_params, "int")
        .Meta(Shit::FieldMeta{.displayName = "Parameters", .tooltip = "参数列表", .readOnly = true, .serializeAlways = true})
        .Field("m_transitions",
            &Shit::Animator::m_transitions, "int")
        .Meta(Shit::FieldMeta{.displayName = "Transitions", .tooltip = "状态转换列表", .readOnly = true, .serializeAlways = true})
        .Field("m_currentStateDisplay",
            &Shit::Animator::m_currentStateDisplay, "std::string")
        .Meta(Shit::FieldMeta{.displayName = "Current State", .readOnly = true})
        .Field("m_playingDisplay",
            &Shit::Animator::m_playingDisplay, "bool")
        .Meta(Shit::FieldMeta{.displayName = "Playing", .readOnly = true})
        .Factory<Animator>()
        .Register<Animator>();
    return true;
}

} // namespace Shit
