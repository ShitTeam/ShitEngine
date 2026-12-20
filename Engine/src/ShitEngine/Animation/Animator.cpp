#include "ShitEngine/Core/pch.h"
#include "ShitEngine/Animation/Animator.h"

#include "ShitEngine/Render/Animation.h"
#include "ShitEngine/Component/SpriteRenderer.h"
#include "ShitEngine/Core/Time.h"
#include "ShitEngine/Core/Log.h"
#include "ShitEngine/Resource/ResourceManager.h"
#include "ShitEngine/GameObject/GameObject.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace Shit {

    // ═══════════════════════════════════════════════════════════
    // 运行时状态加载辅助
    // ═══════════════════════════════════════════════════════════

    // Phase 1.6：原先此处有 stateToJson/stateFromJson/parameterToJson/
    // parameterFromJson/transitionToJson/transitionFromJson 六份手写 JSON 映射，
    // 服务于 m_animatorData 字符串载体。载体退役后这些全部删除——
    // 容器字段的编解码由 FieldCodec 按反射元数据统一完成。

    /// 从 .anim 文件读取 AnimationClip（运行时/编辑器共用）
    static bool loadClipFromFile(const std::string& path, AnimationClip& out) {
        std::ifstream f(path);
        if (!f.is_open()) return false;
        try {
            nlohmann::json j;
            f >> j;
            return out.fromJson(j);
        } catch (...) { return false; }
    }

    // ═══════════════════════════════════════════════════════════

    Animator::Animator() = default;
    Animator::~Animator() = default;

    void Animator::onAttach() {
        Behavior::onAttach();
    }

    void Animator::onStart() {
        if (m_states.empty()) return;
        // 优先进入入口状态；无入口则第一个
        int entry = -1;
        for (size_t i = 0; i < m_states.size(); ++i)
            if (m_states[i].isEntry) { entry = static_cast<int>(i); break; }
        if (entry < 0) entry = 0;
        enterState(entry);
    }

    void Animator::onUpdate() {
        if (!m_isPlaying || m_currentState < 0) return;

        // 1. 推进当前状态动画
        if (m_currentAnimation) {
            m_animTime += Time::GetDeltaTime();
            if (!m_currentAnimation->isLooping()) {
                const float total = m_currentAnimation->getTotalDuration();
                if (total > 0.0f && m_animTime >= total)
                    m_animTime = total;
            }
            applyCurrentFrame();
        }

        // 2. 求值转换
        if (evaluateTransitions()) {
            // 已切换（enterState 内部重建 Animation 并写回首帧）
            return;
        }
    }

    void Animator::onDestroy() {
        Behavior::onDestroy();
        m_currentState = -1;
        m_currentAnimation.reset();
        m_isPlaying = false;
        m_states.clear();
        m_params.clear();
        m_transitions.clear();
    }

    void Animator::onAfterDeserialize() {
        // Phase 1.6：反射已把 .scene 里的 JSON 数组直接写进 m_states/m_params/
        // m_transitions（容器字段），无需再解析字符串载体。
        // 唯一还需要做的是按 assetPath 加载 .anim 资产（那是运行时缓存，不是序列化数据）。
        for (auto& s : m_states) {
            if (!s.assetPath.empty()) {
                AnimationClip clip;
                if (loadClipFromFile(ResourceManager::ResolveAssetPath(s.assetPath), clip))
                    s.clip = std::move(clip);
                else
                    ST_CORE_WARN("[Animator] 状态 '{}' 的 .anim 资产加载失败: {}", s.name, s.assetPath);
            }
        }
        notifyDataChanged();   // 刷新代数 + 只读展示字段
    }

    void Animator::onFieldChanged(const std::string& fieldName) {
        // 任一容器被整体替换（编辑器/脚本）→ 刷新代数，编辑器据此重建状态机图。
        // 不再有"解析 JSON 载体"这一步——容器本身就是真值。
        if (fieldName == "m_states" || fieldName == "m_params" || fieldName == "m_transitions") {
            notifyDataChanged();
        }
    }

    void Animator::notifyDataChanged() {
        ++m_dataGeneration;
        m_currentStateDisplay = m_currentState >= 0 && m_currentState < static_cast<int>(m_states.size())
                                  ? m_states[static_cast<size_t>(m_currentState)].name : "";
        m_playingDisplay = m_isPlaying;
    }

    void Animator::syncData() {
        // Phase 1.6：三张表本身就是反射字段，不再有"序列化到 JSON 字符串"这一步。
        // 保留本入口是因为编辑器已按这个名字调用（语义变为"标记数据已变更"）。
        notifyDataChanged();
    }

    // ═══════════════════════════════════════════════════════════
    // 参数驱动
    // ═══════════════════════════════════════════════════════════

    int Animator::findParam(const std::string& name) const {
        for (size_t i = 0; i < m_params.size(); ++i)
            if (m_params[i].name == name) return static_cast<int>(i);
        return -1;
    }

    void Animator::setFloat(const std::string& name, float value) {
        int i = findParam(name);
        if (i < 0) return;
        if (m_params[static_cast<size_t>(i)].type != AnimatorParamType::Float) return;
        m_params[static_cast<size_t>(i)].floatValue = value;
    }

    void Animator::setBool(const std::string& name, bool value) {
        int i = findParam(name);
        if (i < 0) return;
        if (m_params[static_cast<size_t>(i)].type != AnimatorParamType::Bool) return;
        m_params[static_cast<size_t>(i)].boolValue = value;
    }

    void Animator::setTrigger(const std::string& name) {
        int i = findParam(name);
        if (i < 0) return;
        if (m_params[static_cast<size_t>(i)].type != AnimatorParamType::Trigger) return;
        m_params[static_cast<size_t>(i)].boolValue = true;  // 触发标志；求值后由 checkTransition 消耗
    }

    // ═══════════════════════════════════════════════════════════
    // 状态/参数/转换管理
    // ═══════════════════════════════════════════════════════════

    const AnimatorState* Animator::stateAt(int index) const {
        if (index < 0 || index >= static_cast<int>(m_states.size())) return nullptr;
        return &m_states[static_cast<size_t>(index)];
    }

    const std::string& Animator::currentStateName() const {
        static const std::string kEmpty;
        const AnimatorState* s = stateAt(m_currentState);
        return s ? s->name : kEmpty;
    }

    const AnimatorParameter* Animator::paramAt(int index) const {
        if (index < 0 || index >= static_cast<int>(m_params.size())) return nullptr;
        return &m_params[static_cast<size_t>(index)];
    }

    const AnimatorTransition* Animator::transitionAt(int index) const {
        if (index < 0 || index >= static_cast<int>(m_transitions.size())) return nullptr;
        return &m_transitions[static_cast<size_t>(index)];
    }

    int Animator::addParam(const std::string& name, AnimatorParamType type) {
        std::string base = name.empty() ? "Param" : name;
        std::string candidate = base;
        int n = 1;
        while (findParam(candidate) >= 0) candidate = base + " (" + std::to_string(n++) + ")";
        AnimatorParameter p;
        p.name = candidate;
        p.type = type;
        m_params.push_back(std::move(p));
        notifyDataChanged();
        return static_cast<int>(m_params.size()) - 1;
    }

    bool Animator::setParam(int index, const AnimatorParameter& param) {
        if (index < 0 || index >= static_cast<int>(m_params.size())) return false;
        m_params[static_cast<size_t>(index)] = param;
        notifyDataChanged();
        return true;
    }

    bool Animator::removeParam(int index) {
        if (index < 0 || index >= static_cast<int>(m_params.size())) return false;
        const std::string removedName = m_params[static_cast<size_t>(index)].name;
        m_params.erase(m_params.begin() + index);
        // 清理引用该参数的转换条件
        for (auto& t : m_transitions) {
            t.conditions.erase(
                std::remove_if(t.conditions.begin(), t.conditions.end(),
                               [&](const AnimatorTransitionCondition& c) { return c.parameter == removedName; }),
                t.conditions.end());
        }
        notifyDataChanged();
        return true;
    }

    int Animator::addState(const std::string& name) {
        std::string base = name.empty() ? "State" : name;
        std::string candidate = base;
        int n = 1;
        bool exists = true;
        while (exists) {
            exists = false;
            for (const auto& s : m_states) if (s.name == candidate) { exists = true; break; }
            if (exists) candidate = base + " (" + std::to_string(n++) + ")";
        }
        AnimatorState s;
        s.name = candidate;
        if (m_states.empty()) s.isEntry = true;  // 首状态自动为入口
        m_states.push_back(std::move(s));
        notifyDataChanged();
        return static_cast<int>(m_states.size()) - 1;
    }

    bool Animator::setState(int index, const AnimatorState& state) {
        if (index < 0 || index >= static_cast<int>(m_states.size())) return false;
        m_states[static_cast<size_t>(index)] = state;
        // 若正在播放且是当前状态，重新进入以反映剪辑变化
        if (m_currentState == index && m_isPlaying) enterState(index);
        notifyDataChanged();
        return true;
    }

    bool Animator::removeState(int index) {
        if (index < 0 || index >= static_cast<int>(m_states.size())) return false;
        // 移除的是当前状态 → 停止
        if (m_currentState == index) {
            m_currentState = -1;
            m_currentAnimation.reset();
            m_isPlaying = false;
        } else if (m_currentState > index) {
            --m_currentState;  // 索引左移
        }
        m_states.erase(m_states.begin() + index);
        // 清理引用该索引的转换（并修正更大索引的 from/to）
        for (auto it = m_transitions.begin(); it != m_transitions.end();) {
            if (it->fromState == index || it->toState == index) { it = m_transitions.erase(it); continue; }
            if (it->fromState > index) --it->fromState;
            if (it->toState > index) --it->toState;
            ++it;
        }
        notifyDataChanged();
        return true;
    }

    int Animator::addTransition(int fromState, int toState) {
        if (toState < 0 || toState >= static_cast<int>(m_states.size())) return -1;
        AnimatorTransition t;
        t.fromState = fromState;
        t.toState = toState;
        m_transitions.push_back(std::move(t));
        notifyDataChanged();
        return static_cast<int>(m_transitions.size()) - 1;
    }

    bool Animator::setTransition(int index, const AnimatorTransition& transition) {
        if (index < 0 || index >= static_cast<int>(m_transitions.size())) return false;
        m_transitions[static_cast<size_t>(index)] = transition;
        notifyDataChanged();
        return true;
    }

    bool Animator::removeTransition(int index) {
        if (index < 0 || index >= static_cast<int>(m_transitions.size())) return false;
        m_transitions.erase(m_transitions.begin() + index);
        notifyDataChanged();
        return true;
    }

    // ═══════════════════════════════════════════════════════════
    // 运行时
    // ═══════════════════════════════════════════════════════════

    void Animator::enterState(int index) {
        if (index < 0 || index >= static_cast<int>(m_states.size())) return;
        AnimatorState& s = m_states[static_cast<size_t>(index)];
        m_currentState = index;
        m_animTime = 0.0f;
        m_isPlaying = true;
        m_currentStateDisplay = s.name;
        m_playingDisplay = true;

        // 确保帧数据展开（代码直接构造 clip 设 frames 时补全 frameSprites，幂等）
        AnimationClip& clip = s.clip;
        clip.expandFramesToSprites();
        if (clip.frameSprites.empty()) {
            m_currentAnimation.reset();
            return;
        }
        auto anim = std::make_unique<Animation>(clip.duration, clip.loop);
        for (const auto& f : clip.frameSprites)
            anim->addFrame(f);
        // 逐帧独立时长（P29 Dope Sheet）：长度匹配时传给运行时
        if (clip.frameDurations.size() == clip.frameSprites.size())
            anim->setFrameDurations(clip.frameDurations);
        m_currentAnimation = std::move(anim);
        applyCurrentFrame();
    }

    void Animator::setCurrentState(int index) {
        if (index >= 0 && index < static_cast<int>(m_states.size()))
            enterState(index);
    }

    bool Animator::checkTransition(const AnimatorTransition& t) const {
        for (const auto& c : t.conditions) {
            int pi = findParam(c.parameter);
            const AnimatorParameter* p = pi >= 0 ? &m_params[static_cast<size_t>(pi)] : nullptr;
            switch (c.type) {
                case AnimatorConditionType::FloatGt:
                    if (!p || p->type != AnimatorParamType::Float || !(p->floatValue > c.threshold)) return false;
                    break;
                case AnimatorConditionType::FloatLt:
                    if (!p || p->type != AnimatorParamType::Float || !(p->floatValue < c.threshold)) return false;
                    break;
                case AnimatorConditionType::FloatEq:
                    if (!p || p->type != AnimatorParamType::Float || std::fabs(p->floatValue - c.threshold) > 0.001f) return false;
                    break;
                case AnimatorConditionType::Bool:
                    if (!p || p->type != AnimatorParamType::Bool || p->boolValue != c.boolValue) return false;
                    break;
                case AnimatorConditionType::Trigger:
                    if (!p || p->type != AnimatorParamType::Trigger || !p->boolValue) return false;
                    break;
            }
        }
        return true;
    }

    bool Animator::evaluateTransitions() {
        if (m_currentState < 0 || m_transitions.empty()) return false;
        // 先求值当前状态的精确转换，再求值"任意状态"转换（from=-1）
        for (const auto& t : m_transitions) {
            if (t.fromState != m_currentState) continue;
            if (t.toState < 0 || t.toState >= static_cast<int>(m_states.size())) continue;
            if (checkTransition(t)) {
                // 消耗本转换用到的 trigger 参数
                for (const auto& c : t.conditions)
                    if (c.type == AnimatorConditionType::Trigger) {
                        int pi = findParam(c.parameter);
                        if (pi >= 0) m_params[static_cast<size_t>(pi)].boolValue = false;
                    }
                enterState(t.toState);
                return true;
            }
        }
        for (const auto& t : m_transitions) {
            if (t.fromState != -1) continue;
            if (t.toState == m_currentState || t.toState < 0 || t.toState >= static_cast<int>(m_states.size())) continue;
            if (checkTransition(t)) {
                for (const auto& c : t.conditions)
                    if (c.type == AnimatorConditionType::Trigger) {
                        int pi = findParam(c.parameter);
                        if (pi >= 0) m_params[static_cast<size_t>(pi)].boolValue = false;
                    }
                enterState(t.toState);
                return true;
            }
        }
        return false;
    }

    void Animator::applyCurrentFrame() {
        if (!m_currentAnimation || m_currentAnimation->getFrameCount() == 0) return;
        AnimFrame frame = m_currentAnimation->getFrame(m_animTime);
        auto* owner = getOwner();
        if (!owner) return;
        if (auto* sprite = owner->getComponent<SpriteRenderer>()) {
            if (!frame.texturePath.empty())
                sprite->setTexturePath(frame.texturePath);
            sprite->setSourceRect(frame.rect);
        }
    }
}
