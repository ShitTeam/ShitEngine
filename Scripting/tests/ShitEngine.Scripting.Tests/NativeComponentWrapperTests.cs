using System;
using Xunit;

namespace ShitEngine.Tests
{
    /// <summary>
    /// 托管包装类 / 层级 / 场景 API 的语义测试（用手写 FakeWorld 驱动）。
    /// </summary>
    public class NativeComponentWrapperTests
    {
        [Fact]
        public void Hierarchy_ParentAndChildren_AreBidirectional()
        {
            using var fixture = new FakeWorldFixture();
            GameObject parent = Scene.CreateGameObject("Parent");
            GameObject child = Scene.CreateGameObject("Child");

            child.SetParent(parent);

            Assert.True(child.Parent.IsValid);
            Assert.Equal(parent.Handle, child.Parent.Handle);
            Assert.Single(parent.Children);
            Assert.Equal(child.Handle, parent.Children[0].Handle);

            child.SetParent(null);
            Assert.False(child.Parent.IsValid);
            Assert.Empty(parent.Children);
        }

        [Fact]
        public void Hierarchy_SetParentRejectsCycle()
        {
            using var fixture = new FakeWorldFixture();
            GameObject a = Scene.CreateGameObject("A");
            GameObject b = Scene.CreateGameObject("B");
            b.SetParent(a);

            // a 挂到自己的子孙 b 上必须被拒绝（否则父子链成环）
            a.SetParent(b);
            Assert.False(a.Parent.IsValid);
            Assert.Equal(a.Handle, b.Parent.Handle);
        }

        [Fact]
        public void Scene_LoadScene_ForwardsPath()
        {
            using var fixture = new FakeWorldFixture();
            Assert.True(Scene.LoadScene("Scenes/Level2.scene"));
            Assert.Equal("Scenes/Level2.scene", fixture.World.LastLoadedScene);
            Assert.False(Scene.LoadScene(""));
        }

        [Fact]
        public void Scene_InstantiatePrefab_CreatesObject()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.InstantiatePrefab("Assets/enemy.prefab", "Enemy1");

            Assert.True(go.IsValid);
            Assert.Equal("Enemy1", go.Name);
            Assert.Equal("Assets/enemy.prefab", fixture.World.LastInstantiatedPrefab);
            Assert.False(Scene.InstantiatePrefab("").IsValid);
        }

        [Fact]
        public void SpriteRenderer_FieldsAndProperties_RoundTrip()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.CreateGameObject("Sprite");
            SpriteRenderer sprite = go.AddComponent<SpriteRenderer>()!;

            sprite.TexturePath = "art/hero.png";
            sprite.Flipped = true;
            sprite.ZIndex = 12;
            sprite.SourceRectX = 16f;

            Assert.Equal("art/hero.png", sprite.TexturePath);
            Assert.True(sprite.Flipped);
            Assert.Equal(12, sprite.ZIndex);
            Assert.Equal(16f, sprite.SourceRectX);
        }

        [Fact]
        public void Camera_FieldsAndTransforms_Forward()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.CreateGameObject("Cam");
            Camera camera = go.AddComponent<Camera>()!;

            camera.Zoom = 2.5f;
            camera.Priority = 3;
            camera.WorldSize = new Vector2(800f, 600f);

            Assert.Equal(2.5f, camera.Zoom);
            Assert.Equal(3, camera.Priority);
            Assert.Equal(new Vector2(800f, 600f), camera.WorldSize);
            Assert.Equal(new Vector2(10f, 20f), camera.WorldToScreen(new Vector2(10f, 20f)));
        }

        [Fact]
        public void AudioSource_ControlsPlayback()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.CreateGameObject("Speaker");
            AudioSource audio = go.AddComponent<AudioSource>()!;

            audio.AudioPath = "audio/bgm.ogg";
            audio.Volume = 0.5f;
            audio.Loop = true;
            audio.Play();

            Assert.Equal("audio/bgm.ogg", audio.AudioPath);
            Assert.Equal(0.5f, audio.Volume);
            Assert.True(audio.Loop);
            Assert.True(fixture.World.AudioIsPlaying);

            audio.Stop();
            Assert.False(fixture.World.AudioIsPlaying);
        }

        [Fact]
        public void RigidBody_AndJoint_WrappersWork()
        {
            using var fixture = new FakeWorldFixture();
            GameObject a = Scene.CreateGameObject("A");
            GameObject b = Scene.CreateGameObject("B");
            RigidBody2D bodyA = a.AddComponent<RigidBody2D>()!;
            RigidBody2D bodyB = b.AddComponent<RigidBody2D>()!;

            bodyA.Type = RigidBody2D.BodyType.Dynamic;
            bodyA.GravityScale = 0.25f;
            bodyA.LinearVelocity = new Vector2(3f, -4f);

            Assert.Equal(RigidBody2D.BodyType.Dynamic, bodyA.Type);
            Assert.Equal(0.25f, bodyA.GravityScale);
            Assert.Equal(new Vector2(3f, -4f), bodyA.LinearVelocity);

            Joint2D joint = a.AddComponent<Joint2D>()!;
            joint.Type = Joint2D.JointType.Revolute;
            joint.ConnectedBody = bodyB;
            joint.Anchor = new Vector2(5f, 6f);

            Assert.Equal(Joint2D.JointType.Revolute, joint.Type);
            Assert.NotNull(joint.ConnectedBody);
            Assert.Equal(bodyB.Uuid, joint.ConnectedBody!.Uuid);
            Assert.Equal(new Vector2(5f, 6f), joint.Anchor);
        }

        [Fact]
        public void Animator_AndAnimation_ForwardCalls()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.CreateGameObject("Player");
            Animator animator = go.AddComponent<Animator>()!;
            AnimationComponent animation = go.AddComponent<AnimationComponent>()!;

            animator.SetFloat("speed", 2f);
            animator.SetBool("grounded", true);
            animator.SetTrigger("jump");
            animator.SetCurrentState(1);

            Assert.Equal(2f, fixture.World.AnimatorFloats["speed"]);
            Assert.Contains("grounded", fixture.World.AnimatorBools);
            Assert.Contains("jump", fixture.World.AnimatorTriggers);
            Assert.Equal(1, animator.CurrentStateIndex);
            Assert.Equal(3, animator.StateCount);

            Assert.True(animation.Play("run"));
            Assert.True(animation.IsPlaying);
            Assert.Equal("run", animation.CurrentName);
            animation.Pause();
            Assert.False(animation.IsPlaying);
        }

        [Fact]
        public void UIText_AndTilemap_RoundTripFields()
        {
            using var fixture = new FakeWorldFixture();
            GameObject go = Scene.CreateGameObject("UI");
            UIText text = go.AddComponent<UIText>()!;
            text.Text = "你好";
            text.FontSize = 32f;
            text.Anchor = UIText.TextAnchor.Right;
            text.Color = new Color(10, 20, 30, 40);

            Assert.Equal("你好", text.Text);
            Assert.Equal(32f, text.FontSize);
            Assert.Equal(UIText.TextAnchor.Right, text.Anchor);
            Assert.Equal(new Color(10, 20, 30, 40), text.Color);

            GameObject map = Scene.CreateGameObject("Map");
            Tilemap tilemap = map.AddComponent<Tilemap>()!;
            tilemap.Tiles = new[] { 1, 2, 3, 4 };
            Assert.Equal(new[] { 1, 2, 3, 4 }, tilemap.Tiles);
        }
    }
}
