#pragma once
#include "../core/World.h"
#include "../components/ElementStatus.h"
#include "../importFiles/myUnorderedMap.hpp"
#include <utility>

struct DamageQueue;  // 前向声明：头文件只存指针，不引入完整定义

// 规则表键哈希：两个元素各占一字节拼接。
struct ReactionRuleKeyHash {
    size_t operator()(const std::pair<ElementType, ElementType>& k) const noexcept {
        return (static_cast<size_t>(static_cast<uint8_t>(k.first))  << 8)
             |  static_cast<size_t>(static_cast<uint8_t>(k.second));
    }
};

// 一条反应规则：触发元素 + 目标附着元素 → 反应结果与消耗方式。
struct ReactionRule {
    ElementType  trigger;
    ElementType  target;
    ReactionType result;
    bool         consumes_target;
    bool         consumes_trigger;
    float        target_cost_per_trigger = 1.0f;
};

// ElementReactionSystem：流水线第 8 步，元素附着/衰减/反应解析，update 内按四阶段顺序推进；
// 只产出 DamageQueue 伤害事件，由 DamageSystem 统一结算。
class ElementReactionSystem : public System {
public:
    // 注册全部元素反应规则。
    ElementReactionSystem();
    // 推进本帧四阶段反应流水线。
    void update(World& world, float dt) override;

private:
    // 改良 unordered_map，提升查表缓存命中率。
    myUnorderedMap<
        std::pair<ElementType, ElementType>,
        ReactionRule,
        ReactionRuleKeyHash
    > m_rule_map;

    // 查表；未命中返回 nullptr。
    const ReactionRule* find_rule(ElementType trigger, ElementType target) const;

    // 阶段 1：各附着槽独立自然衰减。
    void decay_slots(ElementStatus& elem, float dt);

    // 阶段 2：感电 1 秒 DoT 节拍（水/雷各 -0.4），写脉冲反应标签 + 剧变伤害。
    void tick_electrocharged_dot(ElementStatus& elem, float dt, DamageQueue* dq, Entity e, float em);

    // 构建反应优先级：雷优先，其余按槽序；返回有效槽数。
    int build_priority_slots(ElementStatus& elem, ElementStatus::AttachedSlot** ordered_out);
};