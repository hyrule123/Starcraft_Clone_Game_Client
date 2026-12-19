#pragma once
#include <Engine/Game/GameObject.h>

#include <SCSimulator/Include/SCSimulatorTypes.h>

namespace sc
{
    class SCUnitObj :
        public engine::GameObject
    {
        ENTITY_INFO(SCUnitObj, engine::GameObject);

	public:
        SCUnitObj();
        virtual ~SCUnitObj() override;

		void SetSnapshot(const SCSim::UnitData& snapshot) { unit_data_cache_ = snapshot; }
		const SCSim::UnitData& GetSnapshot() const { return unit_data_cache_; }

    private:
		SCSim::UnitData unit_data_cache_ = {};
    };
}