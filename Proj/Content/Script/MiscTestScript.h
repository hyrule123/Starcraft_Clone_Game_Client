#pragma once
#include <Engine/Game/Component/Script.h>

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
    };
}


