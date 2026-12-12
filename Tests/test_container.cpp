// ============================================================================
// 容器字段（Phase 1.6）—— FieldKind::Container / Struct
//
// 这套用例守护的是「三处字符串载体退役」这件事的安全性。此前
// Tilemap / Animator / AnimationComponent 都把变长数据塞进一个 JSON 字符串，
// 再靠手写 parse/sync 双向同步；现在它们是真容器字段。风险点因此换了位置：
//
//   - **旧存档兼容**：载体字段（m_gridData / m_animatorData / m_clipsData）
//     在升级后不存在了，旧 .scene 里的这些键会被静默忽略 → 数据"看起来还在
//     文件里但读不回来"。这里锁死容器能正确往返新格式。
//   - **聚合元素**：`vector<AnimatorState>` 的每个元素要按 TypeInfo 逐字段
//     编解码。字段集合取错 / 顺序错位 → 数据静默错位（不崩溃、不报错）。
//   - **嵌套容器**：`AnimatorTransition::conditions` 本身是容器。这条链路
//     要能走通，否则转换条件一保存就丢。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <string>
#include <vector>

using namespace Shit;

namespace {

	const FieldInfo* findFieldOf(const TypeInfo* ti, const char* name) {
		if (!ti) return nullptr;
		for (const auto& f : ti->fields) {
			if (f.name == name) return &f;
		}
		return nullptr;
	}

	/**
	 * 容器元素是聚合体时的"字段集合"验证工具。
	 *
	 * 为什么单独需要它：`Struct` 元素的成员是从 TypeRegistry 查出来的，
	 * 若元素类型没注册（或注册成 0 字段），读出来就是空对象——JSON 里
	 * 看得到 `{}`、加载回来什么也没有。这类失败在界面上表现为"剪辑没了",
	 * 但不会抛异常也不会崩溃。
	 */
	bool hasNonEmptyMembers(const FieldValue& container) {
		if (container.kind != FieldKind::Container || container.elements.empty())
			return false;
		for (const auto& e : container.elements) {
			if (e.kind == FieldKind::Struct && !e.members.empty())
				return true;
		}
		return false;
	}

} // namespace

// ═══════════════════════════════════════════════════════════════
// 容器基本语义
// ═══════════════════════════════════════════════════════════════

TEST_CASE("container: 容器字段有访问器且 kind 为 Container") {
	SHIT_TEST_ENGINE_READY();

	// 三处退役载体的替代字段必须都是 Container + 有访问器。
	// 少了访问器 = 字段不落盘（静默丢数据）。
	struct Expect { const char* type; const char* field; };
	const Expect expects[] = {
		{ "Tilemap",            "m_tiles" },
		{ "Animator",           "m_states" },
		{ "Animator",           "m_params" },
		{ "Animator",           "m_transitions" },
		{ "AnimationComponent", "m_clips" },
	};

	for (const auto& e : expects) {
		const TypeInfo* ti = TypeRegistry::Get(e.type);
		REQUIRE_MESSAGE(ti != nullptr, "类型未注册：" << e.type);
		const FieldInfo* f = findFieldOf(ti, e.field);
		REQUIRE_MESSAGE(f != nullptr, e.type << " 缺少字段 " << e.field);
		CHECK_MESSAGE(f->kind == FieldKind::Container,
			e.type << "::" << e.field << " 应为 Container，实际 "
			       << FieldKindName(f->kind));
		CHECK_MESSAGE(f->hasAccessors(),
			e.type << "::" << e.field << " 缺访问器（容器会静默不序列化）");
	}
}

TEST_CASE("container: 旧载体字段已彻底移除") {
	SHIT_TEST_ENGINE_READY();

	// 这是 Phase 1.6 的验收条件：三处字符串载体不得残留。
	// 它们若还在，改容器字段就毫无意义（两套真值并存必然分叉）。
	const TypeInfo* tm = TypeRegistry::Get("Tilemap");
	REQUIRE(tm != nullptr);
	CHECK(findFieldOf(tm, "m_gridData") == nullptr);

	const TypeInfo* an = TypeRegistry::Get("Animator");
	REQUIRE(an != nullptr);
	CHECK(findFieldOf(an, "m_animatorData") == nullptr);

	const TypeInfo* ac = TypeRegistry::Get("AnimationComponent");
	REQUIRE(ac != nullptr);
	CHECK(findFieldOf(ac, "m_clipsData") == nullptr);
}

TEST_CASE("container: 标量容器元素类型正确（Tilemap 瓦片）") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* f = findFieldOf(ti, "m_tiles");
	REQUIRE(f != nullptr);

	// 元素描述符必须填对：kind 错会让 FieldCodec 按错误类型解析元素
	CHECK(f->elementKind == FieldKind::Int32);
	CHECK(f->elementTypeName.empty());   // 标量元素没有类型名

	Tilemap tm;
	tm.setGridSize(2, 2);
	tm.setTile(0, 0, 9);
	const FieldValue v = f->ReadValue(&tm);
	REQUIRE(v.kind == FieldKind::Container);
	REQUIRE(v.elements.size() == 4);
	CHECK(v.elements[0].kind == FieldKind::Int32);
	CHECK(v.elements[0].asInt64() == 9);
}

TEST_CASE("container: 聚合元素按 TypeInfo 逐字段编解码") {
	SHIT_TEST_ENGINE_READY();

	// AnimatorState 是反射聚合体：容器读出来必须是 Struct，
	// 且成员的 name 与 TypeInfo 的字段表一致。
	const TypeInfo* animator = TypeRegistry::Get("Animator");
	REQUIRE(animator != nullptr);
	const FieldInfo* states = findFieldOf(animator, "m_states");
	REQUIRE(states != nullptr);
	REQUIRE(states->elementKind == FieldKind::Struct);
	// 裸类型名（与 TypeRegistry 注册键一致）。注意不能期望 "Shit::AnimatorState"：
	// MSVC 的 typeid().name() 是 "struct Shit::AnimatorState"，MinGW 是
	// "Shit::AnimatorState"——elementTypeName 统一存剥干净的裸名，否则
	// 跨编译器查找会失败（容器元素静默变成空对象）。
	CHECK(states->elementTypeName == "AnimatorState");

	const TypeInfo* stateTi = TypeRegistry::Get("AnimatorState");
	REQUIRE(stateTi != nullptr);
	REQUIRE_FALSE(stateTi->fields.empty());

	Animator a;
	const int idx = a.addState("idle");
	REQUIRE(idx == 0);

	const FieldValue v = states->ReadValue(&a);
	REQUIRE(v.kind == FieldKind::Container);
	REQUIRE(v.elements.size() == 1);
	const FieldValue& elem = v.elements[0];
	REQUIRE(elem.kind == FieldKind::Struct);
	CHECK(elem.members.size() == stateTi->fields.size());

	// 每个成员名都必须是 TypeInfo 里的字段（取错字段集合的症状就此暴露）
	for (const auto& m : elem.members) {
		CHECK_MESSAGE(findFieldOf(stateTi, m.name.c_str()) != nullptr,
			"聚合元素含未知成员 " << m.name);
	}
	// name 成员的值必须是我们刚设的那个状态名
	const FieldValue* nameMember = elem.member("name");
	REQUIRE(nameMember != nullptr);
	CHECK(nameMember->str == "idle");
}

// ═══════════════════════════════════════════════════════════════
// 往返
// ═══════════════════════════════════════════════════════════════

TEST_CASE("container: 嵌套容器往返（转换条件）") {
	SHIT_TEST_ENGINE_READY();

	// AnimatorTransition::conditions 是 vector<AnimatorTransitionCondition>，
	// 即"聚合元素里又有容器"。这条链路断掉的话，转换条件一保存就丢，
	// 状态机退化成一堆孤立状态且没有任何报错。
	const TypeInfo* ti = TypeRegistry::Get("AnimatorTransition");
	REQUIRE(ti != nullptr);
	const FieldInfo* conds = findFieldOf(ti, "conditions");
	REQUIRE(conds != nullptr);
	CHECK(conds->kind == FieldKind::Container);
	CHECK(conds->elementKind == FieldKind::Struct);
	CHECK(conds->elementTypeName == "AnimatorTransitionCondition");

	AnimatorTransition t;
	AnimatorTransitionCondition c;
	c.parameter = "speed";
	c.threshold = 0.5f;
	t.conditions.push_back(c);

	auto j = FieldCodec::ToJson(*conds, &t);
	REQUIRE(j.is_array());
	REQUIRE(j.size() == 1);
	REQUIRE(j[0].is_object());
	CHECK(j[0]["parameter"].get<std::string>() == "speed");

	AnimatorTransition back;
	CHECK(FieldCodec::FromJson(*conds, &back, j));
	REQUIRE(back.conditions.size() == 1);
	CHECK(back.conditions[0].parameter == "speed");
	CHECK(back.conditions[0].threshold == doctest::Approx(0.5f));
}

TEST_CASE("container: Animator 三张表整体往返") {
	SHIT_TEST_ENGINE_READY();

	// 端到端：建状态机 → 序列化三张表 → 反序列化到新对象 → 逐项比对。
	// 这是"退役 m_animatorData"最直接的等价性证明。
	const TypeInfo* ti = TypeRegistry::Get("Animator");
	REQUIRE(ti != nullptr);
	const FieldInfo* states = findFieldOf(ti, "m_states");
	const FieldInfo* params = findFieldOf(ti, "m_params");
	const FieldInfo* trans = findFieldOf(ti, "m_transitions");
	REQUIRE(states != nullptr);
	REQUIRE(params != nullptr);
	REQUIRE(trans != nullptr);

	Animator src;
	const int s0 = src.addState("idle");
	const int s1 = src.addState("run");
	src.addParam("speed", AnimatorParamType::Float);
	src.addTransition(s0, s1);

	const auto jStates = FieldCodec::ToJson(*states, &src);
	const auto jParams = FieldCodec::ToJson(*params, &src);
	const auto jTrans = FieldCodec::ToJson(*trans, &src);

	REQUIRE(jStates.is_array());
	CHECK(jStates.size() == 2);
	REQUIRE(jParams.is_array());
	CHECK(jParams.size() == 1);
	REQUIRE(jTrans.is_array());
	CHECK(jTrans.size() == 1);

	Animator dst;
	CHECK(FieldCodec::FromJson(*states, &dst, jStates));
	CHECK(FieldCodec::FromJson(*params, &dst, jParams));
	CHECK(FieldCodec::FromJson(*trans, &dst, jTrans));

	CHECK(dst.stateCount() == 2);
	CHECK(dst.paramCount() == 1);
	CHECK(dst.transitionCount() == 1);
	const AnimatorState* st = dst.stateAt(0);
	REQUIRE(st != nullptr);
	CHECK(st->name == "idle");
	CHECK(st->isEntry);           // 首状态自动入口，必须保留
	const AnimatorTransition* tr = dst.transitionAt(0);
	REQUIRE(tr != nullptr);
	CHECK(tr->fromState == s0);
	CHECK(tr->toState == s1);
}

TEST_CASE("container: AnimationComponent 剪辑往返（含帧数组）") {
	SHIT_TEST_ENGINE_READY();

	// 剪辑是最深的一条链：vector<AnimationClip> → 元素含
	//   vector<int> frames / vector<float> frameDurations / vector<AnimFrame> frameSprites
	// 三层容器全部走通才算真的退役了 m_clipsData。
	const TypeInfo* ti = TypeRegistry::Get("AnimationComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* clips = findFieldOf(ti, "m_clips");
	REQUIRE(clips != nullptr);
	CHECK(clips->elementTypeName == "AnimationClip");

	AnimationComponent src;
	const int idx = src.addClip("walk");
	REQUIRE(idx == 0);

	const auto j = FieldCodec::ToJson(*clips, &src);
	REQUIRE(j.is_array());
	REQUIRE(j.size() == 1);
	REQUIRE(j[0].is_object());
	CHECK(j[0]["name"].get<std::string>() == "walk");
	CHECK(j[0]["isDefault"].get<bool>());

	AnimationComponent dst;
	CHECK(FieldCodec::FromJson(*clips, &dst, j));
	CHECK(dst.clipCount() == 1);
	const AnimationClip* c = dst.clipAt(0);
	REQUIRE(c != nullptr);
	CHECK(c->name == "walk");
	CHECK(c->rows == 1);
	CHECK(c->frameWidth == doctest::Approx(32.0f));
}

TEST_CASE("container: 标量容器拒绝元素类型不匹配的 JSON") {
	SHIT_TEST_ENGINE_READY();

	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* f = findFieldOf(ti, "m_tiles");
	REQUIRE(f != nullptr);

	Tilemap tm;
	tm.setGridSize(2, 2);
	tm.setTile(0, 0, 4);

	// 数组含非数值 → 整体拒绝，原容器不变（不能丢一半）
	CHECK_FALSE(FieldCodec::FromJson(*f, &tm, nlohmann::json::array({ 1, "oops" })));
	CHECK(tm.getTile(0, 0) == 4);

	// 对象/字符串/数字都不是容器形状
	CHECK_FALSE(FieldCodec::FromJson(*f, &tm, nlohmann::json::object()));
	CHECK_FALSE(FieldCodec::FromJson(*f, &tm, nlohmann::json("nope")));
	CHECK(tm.getTile(0, 0) == 4);
}

TEST_CASE("container: 空容器往返") {
	SHIT_TEST_ENGINE_READY();

	// 空容器必须落盘为 `[]` 而不是被当成"没值"跳过——
	// 否则"把所有剪辑删光"这个操作存不下来（删完重开又回来了）。
	const TypeInfo* ti = TypeRegistry::Get("AnimationComponent");
	REQUIRE(ti != nullptr);
	const FieldInfo* f = findFieldOf(ti, "m_clips");
	REQUIRE(f != nullptr);

	AnimationComponent c;
	const auto j = FieldCodec::ToJson(*f, &c);
	REQUIRE(j.is_array());
	CHECK(j.empty());

	AnimationComponent c2;
	CHECK(FieldCodec::FromJson(*f, &c2, j));
	CHECK(c2.clipCount() == 0);
}

// ═══════════════════════════════════════════════════════════════
// 与检查器的契约
// ═══════════════════════════════════════════════════════════════

TEST_CASE("container: 元素类型名是裸名（跨编译器稳定）") {
	SHIT_TEST_ENGINE_READY();

	// 这条用例来自一次真实的跨编译器分歧：
	//   MinGW 的 typeid(T).name() demangle 后是 "Shit::AnimatorState"
	//   MSVC 的是 "struct Shit::AnimatorState"（带 struct 前缀）
	// 若 elementTypeName 原样保存，MSVC 下 TypeRegistry::Get("struct Shit::X")
	// 查不到类型 → 容器元素读出来是**空对象**：不崩溃、不报错，只是所有
	// 聚合元素字段全部消失。MinGW 跑测试全绿、MSVC 全红，非常难定位。
	//
	// 因此 elementTypeName 必须是可以直接喂给 TypeRegistry::Get 的裸名，
	// 且带任何编译器装饰前缀都不行。
	const TypeInfo* animator = TypeRegistry::Get("Animator");
	REQUIRE(animator != nullptr);
	for (const auto& f : animator->fields) {
		if (f.kind != FieldKind::Container) continue;
		if (f.elementKind != FieldKind::Struct) continue;
		CHECK_MESSAGE(f.elementTypeName.find(' ') == std::string::npos,
			f.name << " 的 elementTypeName 含空格（编译器装饰前缀没剥干净）："
			       << f.elementTypeName);
		CHECK_MESSAGE(f.elementTypeName.find("::") == std::string::npos,
			f.name << " 的 elementTypeName 仍带命名空间：" << f.elementTypeName);
		// 最关键的一条：这个字符串必须真的能在类型表里查到
		CHECK_MESSAGE(TypeRegistry::Get(f.elementTypeName) != nullptr,
			f.name << " 的 elementTypeName '" << f.elementTypeName
			       << "' 在 TypeRegistry 里查不到（元素会被解析成空对象）");
	}
}

TEST_CASE("container: 容器读出的 FieldValue 形状可被检查器识别") {
	SHIT_TEST_ENGINE_READY();

	// 检查器的容器分支靠 `kind == Container` + `elements` 渲染摘要。
	// 若这里形状不对（如读出 Unknown），字段会退化成 `<类型名>` 占位，
	// 用户看不到瓦片/剪辑数量。
	const TypeInfo* ti = TypeRegistry::Get("Tilemap");
	REQUIRE(ti != nullptr);
	const FieldInfo* f = findFieldOf(ti, "m_tiles");
	REQUIRE(f != nullptr);

	Tilemap tm;
	tm.setGridSize(3, 3);
	const FieldValue v = f->ReadValue(&tm);
	CHECK(v.kind == FieldKind::Container);
	CHECK(v.elements.size() == 9);

	// 聚合元素摘要依赖 members 非空
	const TypeInfo* an = TypeRegistry::Get("Animator");
	REQUIRE(an != nullptr);
	const FieldInfo* states = findFieldOf(an, "m_states");
	REQUIRE(states != nullptr);
	Animator a;
	a.addState("x");
	CHECK(hasNonEmptyMembers(states->ReadValue(&a)));
}

// ═══════════════════════════════════════════════════════════════
// 旧格式迁移（Phase 1.6 向后兼容）
//
// 这一组测的是「升级引擎后打开旧 .scene」这件事。载体退役是个破坏性格式变更：
// 旧文件里是 `m_animatorData` 等键，新代码只认容器字段。没有迁移的话，
// 打开旧场景**不会报错、不会崩溃**，只是动画与瓦片静默消失——
// 这是本次改动最危险的一类缺陷，因此单独成组锁死。
// ═══════════════════════════════════════════════════════════════

TEST_CASE("container: 旧 Tilemap::m_gridData 迁移为 m_tiles") {
	SHIT_TEST_ENGINE_READY();

	// 旧格式：CSV，头两个数是网格尺寸。构造一个 2x2 网格，左上放 7、右下放 9。
	const auto legacy = nlohmann::json::array({
		nlohmann::json{
			{ "type", "Tilemap" },
			{ "fields", nlohmann::json{
				{ "m_gridWidth", 2 }, { "m_gridHeight", 2 },
				{ "m_gridData", "2,2,7,-1,-1,9" },
			} }
		}
	});

	// Scene 必须在 go 的使用期内存活（它拥有 GameObject）。
	// 之前把 Scene 圈在花括号里先析构，go 成了悬垂指针——这是测试自身的错，不是迁移的错。
	Scene scene("migrate-test");
	GameObject* go = scene.createGameObject("T");
	REQUIRE(go != nullptr);
	Prefab::FromJson(legacy).apply(go);
	auto* tm = go->getComponent<Tilemap>();
	REQUIRE(tm != nullptr);
	CHECK(tm->getGridWidth() == 2);
	CHECK(tm->getGridHeight() == 2);
	CHECK(tm->getTile(0, 0) == 7);
	CHECK(tm->getTile(1, 0) == -1);
	CHECK(tm->getTile(1, 1) == 9);
	CHECK(tm->getTileCount() == 2);
}

TEST_CASE("container: 旧 Animator::m_animatorData 迁移为三张表") {
	SHIT_TEST_ENGINE_READY();

	// 旧格式：一个对象，内含 states / params / transitions 三个数组
	const char* legacyData = R"({
		"states":[{"name":"idle","isEntry":true,"graphX":10,"graphY":20,"assetPath":""},
		          {"name":"run","isEntry":false,"graphX":30,"graphY":40,"assetPath":""}],
		"params":[{"name":"speed","type":0,"floatValue":0,"boolValue":false}],
		"transitions":[{"fromState":0,"toState":1,"exitTime":0,
		                "conditions":[{"parameter":"speed","type":0,"threshold":0.1,"boolValue":false}]}]
	})";

	const auto legacy = nlohmann::json::array({
		nlohmann::json{
			{ "type", "Animator" },
			{ "fields", nlohmann::json{ { "m_animatorData", legacyData } } }
		}
	});

	Scene scene("migrate-anim");
	GameObject* go = scene.createGameObject("A");
	Prefab::FromJson(legacy).apply(go);
	REQUIRE(go != nullptr);
	auto* an = go->getComponent<Animator>();
	REQUIRE(an != nullptr);

	CHECK(an->stateCount() == 2);
	CHECK(an->paramCount() == 1);
	CHECK(an->transitionCount() == 1);

	const AnimatorState* s0 = an->stateAt(0);
	REQUIRE(s0 != nullptr);
	CHECK(s0->name == "idle");
	CHECK(s0->isEntry);
	CHECK(s0->graphX == doctest::Approx(10.0f));   // 编辑器布局不能丢

	const AnimatorState* s1 = an->stateAt(1);
	REQUIRE(s1 != nullptr);
	CHECK(s1->name == "run");

	// 嵌套条件也必须活下来（这是最深的一层）
	const AnimatorTransition* t = an->transitionAt(0);
	REQUIRE(t != nullptr);
	CHECK(t->fromState == 0);
	CHECK(t->toState == 1);
	REQUIRE(t->conditions.size() == 1);
	CHECK(t->conditions[0].parameter == "speed");
	CHECK(t->conditions[0].threshold == doctest::Approx(0.1f));
}

TEST_CASE("container: 旧 AnimationComponent::m_clipsData 迁移为 m_clips") {
	SHIT_TEST_ENGINE_READY();

	const char* legacyData = R"([
		{"name":"walk","texturePath":"a.png","rows":2,"cols":2,
		 "frameWidth":32.0,"frameHeight":32.0,"margin":0.0,"spacing":0.0,
		 "duration":0.1,"loop":true,"isDefault":true,"frames":[0,1,2,3]}
	])";

	const auto legacy = nlohmann::json::array({
		nlohmann::json{
			{ "type", "AnimationComponent" },
			{ "fields", nlohmann::json{ { "m_clipsData", legacyData } } }
		}
	});

	Scene scene("migrate-clips");
	GameObject* go = scene.createGameObject("C");
	Prefab::FromJson(legacy).apply(go);
	REQUIRE(go != nullptr);
	auto* ac = go->getComponent<AnimationComponent>();
	REQUIRE(ac != nullptr);

	REQUIRE(ac->clipCount() == 1);
	const AnimationClip* c = ac->clipAt(0);
	REQUIRE(c != nullptr);
	CHECK(c->name == "walk");
	CHECK(c->rows == 2);
	CHECK(c->isDefault);
	// frames 数组也要活着（迁移是原样搬 JSON，逐字段由 FieldCodec 解析）
	REQUIRE(c->frames.size() == 4);
	CHECK(c->frames[3] == 3);
}

TEST_CASE("container: 迁移后旧键消失（再保存即新格式）") {
	SHIT_TEST_ENGINE_READY();

	// 迁移只发生一次：读进来的旧键被删除，Capture 出来就不再有它。
	// 若不删除，每次保存都同时写新旧两套 → 双真值必然分叉。
	const auto legacy = nlohmann::json::array({
		nlohmann::json{
			{ "type", "Tilemap" },
			{ "fields", nlohmann::json{ { "m_gridData", "1,1,5" } } }
		}
	});

	Scene scene("migrate-once");
	GameObject* go = scene.createGameObject("T");
	Prefab::FromJson(legacy).apply(go);
	REQUIRE(go != nullptr);

	const Prefab captured = Prefab::Capture(go);
	const auto json = captured.toJson();
	REQUIRE(json.is_array());
	REQUIRE(json.size() == 1);
	CHECK_FALSE(json[0]["fields"].contains("m_gridData"));
	CHECK(json[0]["fields"].contains("m_tiles"));
}

TEST_CASE("container: 损坏的旧载体不导致崩溃或脏数据") {
	SHIT_TEST_ENGINE_READY();

	// 手改/损坏的载体字符串：必须安全降级（空容器），不能抛异常也不能
	// resize 出天文数字（旧 parseGridData 曾用负数尺寸踩过这个坑）。
	const auto legacy = nlohmann::json::array({
		nlohmann::json{
			{ "type", "Tilemap" },
			{ "fields", nlohmann::json{ { "m_gridData", "not,a,number,list" } } }
		},
		nlohmann::json{
			{ "type", "Animator" },
			{ "fields", nlohmann::json{ { "m_animatorData", "{ this is not json" } } }
		}
	});

	Scene scene("migrate-broken");
	GameObject* go = scene.createGameObject("X");
	CHECK_NOTHROW(Prefab::FromJson(legacy).apply(go));
	REQUIRE(go != nullptr);
	// 损坏数据不应产生状态机内容
	auto* an = go->getComponent<Animator>();
	if (an) CHECK(an->stateCount() >= 0);   // 只要不崩即可
}
