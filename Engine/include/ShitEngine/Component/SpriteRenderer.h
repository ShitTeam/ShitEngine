#pragma once
#include "../Core/Config.h"
#include "RendererComponent.h"
#include "../Render/Sprite.h"
#include "../Math.h"

#include <optional>
#include <SDL3/SDL_rect.h>

struct SDL_Texture;

namespace Shit {
	class CameraComponent;
	class GameObject;

	/**
	 * @brief 精灵组件
	 *
	 * 内部持有 Sprite 对象描述"画什么"。
	 * 整图渲染时 sourceRect 留空；用于 sprite-sheet 逐帧动画时，
	 * 由 AnimationComponent 把当前帧的 Rect 写回 setSourceRect。
	 */
	class SHIT_API SHIT_REFLECT(BlackList) SpriteRenderer : public RendererComponent {
		friend class GameObject;
		SHIT_REFLECT_BODY(SpriteRenderer)
	public:
		SpriteRenderer() = default;
		~SpriteRenderer() override = default;

		void onRender(SDL_Renderer* renderer, const CameraComponent* camera) const override;

		// --- setter & getter ---
		void setTexturePath(const std::string& texturePath); // 非内联：含纹理存在性检查

		/// @brief 正在绘制的纹理路径（来自 `m_sprite`；纹理尚未加载成功时为空）
		///
		/// **注意与 `getConfiguredTexturePath()` 的区别**：这个返回的是"实际画出来的
		/// 东西"，加载失败就是空。需要"用户/存档里配置的路径"时用另一个。
		const std::string& getTexturePath() const { return m_sprite.getTexturePath(); }

		/// @brief 配置的纹理路径（持久化字段 `m_texturePath`；**加载失败也保留**）
		///
		/// 为什么需要两个 getter（此前只有上面那个，于是存在一个静默缺陷）：
		/// `setTexturePath()` 先写 `m_texturePath`，再尝试加载，**只有加载成功**
		/// 才把路径写进 `m_sprite`。因此纹理缺失时 `getTexturePath()` 返回空串，
		/// 而 `m_texturePath`（唯一入档的字段）其实有值——于是：
		///   - 编辑器检查器里 "Texture Path" 显示为空（用户以为路径丢了）；
		///   - 跨语言/脚本读路径拿不到已配置的值（C ABI 的 round-trip 直接失败）；
		///   - 而文件里其实好端端地存着。
		/// 这是"两个语义共用一个名字"的典型后果，拆成两个名字后各自诚实。
		const std::string& getConfiguredTexturePath() const { return m_texturePath; }

		void setSourceRect(const std::optional<Rect>& sourceRect) { m_sprite.setSourceRect(sourceRect); }
		const std::optional<Rect>& getSourceRect() const { return m_sprite.getSourceRect(); }

	void setFlipped(bool flipped) { m_sprite.setFlipped(flipped); }

	/// 是否水平翻转
	SHIT_PROPERTY(isFlipped, setFlipped)
	bool isFlipped() const { return m_sprite.isFlipped(); }

	// --- 属性 getter/setter（SHIT_PROPERTY 用）---

	/// Source Rect X
	SHIT_PROPERTY(getSourceRectX, setSourceRectX)
	float getSourceRectX() const;
	void setSourceRectX(float v);

	/// Source Rect Y
	SHIT_PROPERTY(getSourceRectY, setSourceRectY)
	float getSourceRectY() const;
	void setSourceRectY(float v);

	/// Source Rect Width
	SHIT_PROPERTY(getSourceRectW, setSourceRectW)
	float getSourceRectW() const;
	void setSourceRectW(float v);

	/// Source Rect Height
	SHIT_PROPERTY(getSourceRectH, setSourceRectH)
	float getSourceRectH() const;
	void setSourceRectH(float v);

	void onAfterDeserialize() override;  // 反序列化后按 m_texturePath 重载纹理

	SDL_FRect getGlobalBounds() override;
private:
	/// sourceRect 为空（整图渲染）时按当前纹理尺寸构造全图矩形；
	/// 纹理不可用时退化为 {0,0,0,0}
	Rect fullTextureRect() const;

		SHIT_META(({.displayName = "Texture Path", .tooltip = "纹理文件路径（持久化；反序列化后自动重载）", .assetType = AssetType::Texture}))
		std::string m_texturePath; ///< 纹理路径（序列化用；m_sprite 因 readOnly 不入档）
		SHIT_META(({.displayName = "Sprite Data", .readOnly = true}))
		Sprite m_sprite; ///< 描述"画什么"的数据
	};
}
