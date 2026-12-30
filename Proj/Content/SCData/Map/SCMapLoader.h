#pragma once
#include <Engine/Core/CoreMinimal.h>

#include <Content/SCData/Map/SCMapCommon.h>

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace engine
{
	class TypedBuffer;
	class Texture2D;
}

namespace sc
{
	class MPQFileSystem;
	class SCMapBakeComputePass;

	// 맵 파일(.scm/.scx) 로딩 담당.
	// - 앱 수명 동안 8종 타일셋의 CPU/GPU 데이터와 맵 베이커를 보유한다.
	// - SCResourceManager가 값 멤버로 소유하며, Init은 SCResourceManager::Init에서 1회 호출한다.
	class SCMapLoader
	{
	public:
		SCMapLoader();
		~SCMapLoader();

		SCMapLoader(const SCMapLoader&) = delete;
		SCMapLoader& operator=(const SCMapLoader&) = delete;

		// MPQ 파일 시스템은 초기화(타일셋 로드)에만 사용하고 보관하지 않는다.
		void Init(const MPQFileSystem& mpq_file_system);

		std::unique_ptr<SCMap> LoadSCMap(const std::filesystem::path& map_path);
		// 이미 메모리에 있는 scenario.chk 내용으로 로드 (리플레이용). chk_bytes는 호출 중에만 사용. 실패 시 nullptr
		std::unique_ptr<SCMap> LoadSCMapFromChk(std::span<const uint8_t> chk_bytes);

		// 컴퓨트 셰이더로 맵 인덱스 텍스처를 굽는다. (단순 디버그 / 출력용) 실패 시 nullptr
		std::shared_ptr<engine::Texture2D> LoadMapTextureGPU(const std::filesystem::path& map_path);

		// CPU에서 맵 인덱스 텍스처를 굽는다 (단순 디버그 / 출력용). 실패 시 nullptr
		std::shared_ptr<engine::Texture2D> LoadMapTextureCPU(const std::filesystem::path& map_path);

	private:
		bool LoadTilesetData(const MPQFileSystem& mpq_file_system);
		bool CreateTileSetGPUData();

		// 맵 MPQ에서 scenario.chk를 읽어 파싱. 실패 시 nullopt
		std::optional<SCMapLoadingData> LoadMapLoadingData(const std::filesystem::path& map_path);

		// scenario.chk 내용을 파싱. 실패 시 nullopt
		std::optional<SCMapLoadingData> ParseMapLoadingData(std::vector<uint8_t> chk_bytes);

		// 파싱된 데이터로 SCMap 생성. 실패 시 nullptr. map_data는 비워짐
		std::unique_ptr<SCMap> CreateSCMap(SCMapLoadingData& map_data) const;

		// 로딩 결과 공통 필드(크기, 지형, 유닛, 팔레트/LUT 버퍼)를 SCMap에 채운다
		// 실패 시 false. map_data, out_map은 비워짐.
		[[nodiscard]] bool FillCommonMapFields(SCMapLoadingData& map_data, SCMap& out_map) const;

	private:
		// Index = TileSet Type (Jungle, Desert, Ice, Twilight, etc.)
		std::array<TileSetData, (size_t)TileSetType::kCount> tilesets_ = {};
		std::array<TileSetDataGPU, (size_t)TileSetType::kCount> tileset_gpu_buffers_ = {};

		// 미니맵용 색 번호 변환표 (타일셋별 256개). 팔레트 순환 번호를 가장 가까운 고정 번호로 바꿈
		std::array<std::array<uint8_t, 256>, (size_t)TileSetType::kCount> minimap_color_remaps_ = {};

		std::unique_ptr<SCMapBakeComputePass> sc_map_baker_ = {};

		bool has_initialized_ = false;
	};
}