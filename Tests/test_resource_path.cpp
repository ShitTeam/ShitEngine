// ============================================================================
// 资源路径解析（ResourceManager::ResolveAssetPath）
//
// 路径解析是「导出游戏」与「编辑器内相对路径」两条链路的共同地基：
//   - 未设资产根 → 原样返回（Runtime 的 "resource/..." 兼容）
//   - 设了资产根且根下存在 → 返回绝对路径
//   - 设了资产根但根下不存在 → 回退原样（让调用方收到加载失败，而不是静默成功）
//   - 绝对路径永远原样返回
//
// 这些用例不加载任何真实资源（headless 无渲染器），只验证字符串决策。
// ============================================================================

#include <doctest/doctest.h>

#include "TestEnvironment.h"

#include <ShitEngine.h>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace fs = std::filesystem;

using namespace Shit;

namespace {

	/// 临时目录夹具：构造建目录、析构递归删除（测试间互不影响）
	class TempDir {
	public:
		TempDir() {
			std::error_code ec;
			m_path = fs::temp_directory_path(ec) / ("shittest_" + std::to_string(std::random_device{}()));
			if (ec) m_path = fs::path("shittest_tmp");
			fs::create_directories(m_path, ec);
		}
		~TempDir() {
			std::error_code ec;
			fs::remove_all(m_path, ec);
		}
		TempDir(const TempDir&) = delete;
		TempDir& operator=(const TempDir&) = delete;

		const fs::path& path() const { return m_path; }

		/// 在目录内创建一个空文件，返回相对路径
		std::string touch(const std::string& relative) {
			const fs::path full = m_path / relative;
			fs::create_directories(full.parent_path());
			std::ofstream(full) << "x";
			return relative;
		}

	private:
		fs::path m_path;
	};

	/// RAII：确保测试结束后资产根被复原（全局状态，避免影响其他用例）
	struct AssetRootGuard {
		explicit AssetRootGuard(const std::string& root) { ResourceManager::SetAssetRoot(root); }
		~AssetRootGuard() { ResourceManager::SetAssetRoot(""); }
	};

} // namespace

TEST_CASE("resource: 未设资产根时相对路径原样返回") {
	SHIT_TEST_ENGINE_READY();
	AssetRootGuard guard("");

	CHECK(ResourceManager::GetAssetRoot().empty());
	CHECK(ResourceManager::ResolveAssetPath("Assets/hero.png") == "Assets/hero.png");
	CHECK(ResourceManager::ResolveAssetPath("resource/grass.png") == "resource/grass.png");
}

TEST_CASE("resource: 空路径安全返回空") {
	SHIT_TEST_ENGINE_READY();
	AssetRootGuard guard("");

	CHECK(ResourceManager::ResolveAssetPath("").empty());
}

TEST_CASE("resource: 绝对路径永远原样返回（即使资产根生效）") {
	SHIT_TEST_ENGINE_READY();
	TempDir dir;
	AssetRootGuard guard(dir.path().string());

	const std::string absolute = (dir.path() / "elsewhere.png").string();
	// 文件甚至不必存在——绝对路径不做任何解析
	CHECK(ResourceManager::ResolveAssetPath(absolute) == absolute);
}

TEST_CASE("resource: 资产根下存在的相对路径解析为绝对路径") {
	SHIT_TEST_ENGINE_READY();
	TempDir dir;
	dir.touch("Assets/hero.png");
	AssetRootGuard guard(dir.path().string());

	CHECK(ResourceManager::GetAssetRoot() == dir.path().string());

	const std::string resolved = ResourceManager::ResolveAssetPath("Assets/hero.png");
	CHECK(fs::path(resolved).is_absolute());
	CHECK(fs::exists(resolved));
	// 应确实指向资产根下的那个文件
	CHECK(fs::equivalent(resolved, dir.path() / "Assets" / "hero.png"));
}

TEST_CASE("resource: 资产根下不存在的相对路径回退原样（调用方据此报加载失败）") {
	SHIT_TEST_ENGINE_READY();
	TempDir dir;
	AssetRootGuard guard(dir.path().string());

	const std::string missing = "Assets/nope.png";
	// 不能静默返回一个不存在的绝对路径——那会让"文件缺失"变成"加载失败但原因不明"
	CHECK(ResourceManager::ResolveAssetPath(missing) == missing);
}

TEST_CASE("resource: 切换资产根后解析结果随之改变") {
	SHIT_TEST_ENGINE_READY();
	TempDir a;
	TempDir b;
	a.touch("same.png");
	b.touch("same.png");

	{
		AssetRootGuard guard(a.path().string());
		const std::string ra = ResourceManager::ResolveAssetPath("same.png");
		CHECK(fs::equivalent(ra, a.path() / "same.png"));
	}
	{
		AssetRootGuard guard(b.path().string());
		const std::string rb = ResourceManager::ResolveAssetPath("same.png");
		CHECK(fs::equivalent(rb, b.path() / "same.png"));
	}
}

TEST_CASE("resource: 清空资产根后回到原样返回") {
	SHIT_TEST_ENGINE_READY();
	TempDir dir;
	dir.touch("x.png");

	{
		AssetRootGuard guard(dir.path().string());
		CHECK(fs::path(ResourceManager::ResolveAssetPath("x.png")).is_absolute());
	}
	// guard 析构已清空
	CHECK(ResourceManager::GetAssetRoot().empty());
	CHECK(ResourceManager::ResolveAssetPath("x.png") == "x.png");
}

TEST_CASE("resource: 未缓存资源查询返回 nullptr（懒加载失败不缓存）") {
	SHIT_TEST_ENGINE_READY();
	AssetRootGuard guard("");

	// 不存在的纹理：Load 应返回 nullptr（且不缓存，下次可重试）
	// 注意：headless 下没有 SDL_Renderer，纹理加载本就失败——这里验证的是
	// 「失败返回空指针而不是崩溃 / 返回野指针」
	CHECK(ResourceManager::Find<Texture>("__definitely_missing__.png") == nullptr);
	CHECK(ResourceManager::Load<Texture>("__definitely_missing__.png") == nullptr);
	// 失败后仍不在缓存里（可重试语义）
	CHECK(ResourceManager::Find<Texture>("__definitely_missing__.png") == nullptr);
}

TEST_CASE("resource: 按 uuid 查询未命中返回 nullptr") {
	SHIT_TEST_ENGINE_READY();
	AssetRootGuard guard("");

	CHECK(ResourceManager::GetResourceByUuid(0) == nullptr);
	CHECK(ResourceManager::GetResourceByUuid(0xDEADBEEFCAFEull) == nullptr);
}
