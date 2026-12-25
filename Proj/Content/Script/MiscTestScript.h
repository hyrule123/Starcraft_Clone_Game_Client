#pragma once
#include <Engine/Game/Component/Script.h>

#include <memory>

namespace engine
{
    class Texture2D;
}

namespace sc
{
    class MainGameScene;

    class MiscTestScript :
        public engine::Script
    {
		ENTITY_INFO(MiscTestScript, engine::Script);
    public:
        MiscTestScript();
		virtual ~MiscTestScript() override;

        virtual void Update() override;

    private:
        // [테스트] UIPass 확인용. 콘솔 이미지를 붙이면 삭제
        void PushTestUI();

        std::shared_ptr<engine::Texture2D> ui_test_texture_ = {};
    };
}


