#include <SCSimulator/Include/SCSimulatorAPI.h>

// Header-only library(OpenBW) for interacting with StarCraft: Brood War
#include <stdexcept>	// Since stdexcept is not included, must include it before using std::runtime_error
#include <SCSimulator/openbw/bwgame.h>
#include <SCSimulator/openbw/actions.h>

// Required STL for this source file
#include <string>
#include <string_view>
#include <array>
#include <tuple>
#include <type_traits>
#include <limits>
#include <cassert>
#include <algorithm>

// 헤더에서 전역으로 선언했으므로 정의도 전역
struct SCSim::Context
{
    explicit Context(const char* mpq_dir) : sim(mpq_dir) {}

    bwgame::game_player sim; // OpenBW game_player. 맵 로딩, 프레임 진행, 유닛 생성 등 대부분의 기능을 제공. 유저(player)를 뜻하는 게 아님!
    bwgame::action_state action_st;
    bool map_loaded = false;
    bool broken = false;

    std::array<SCSim::UnitData, SCSim::kMaxUnits> units{};  // GetUnits 결과 버퍼

    std::array<uint32_t, SCSim::kMaxUnits> found_unit_ids = {};  // FindUnitsInRect 결과 버퍼

    // GetSpriteTypes 결과 버퍼. sprites.dat 전체(global_state, 컨텍스트 수명 동안 불변)
	std::array<SCSim::SpriteTypeData, SCSim::kMaxSpriteTypes> sprite_type_buffer = {};

    std::array<SCSim::SpriteData, SCSim::kMaxSprites> sprite_buffer = {};
    std::array<SCSim::ImageData, SCSim::kMaxImages> image_buffer = {};
    // OpenBW players 배열과 같은 크기 (Player::kCount와의 일치는 하단 static_assert로 검증)
    std::array<SCSim::PlayerData, std::tuple_size_v<decltype(bwgame::state::players)>> player_buffer = {};

    // GetSelection 결과 버퍼. OpenBW selection과 같은 구조(플레이어별, 용량 kMaxSelection)
    // 외부 크기는 action_state::selection에서 가져옴 (kMaxActionPlayers와의 일치는 하단 static_assert로 검증)
    std::array<std::array<uint32_t, SCSim::kMaxSelection>,
        std::tuple_size_v<decltype(bwgame::action_state::selection)>> selection_buffers = {};

    // SCSim_GetMegatileStates 결과 버퍼. 맵 최대 크기(kMaxMapTiles²)만큼, 실제 맵 크기만큼만 채움
    std::array<SCSim::MegatileState, static_cast<size_t>(SCSim::kMaxMapMegatiles)* static_cast<size_t>(SCSim::kMaxMapMegatiles)> megatile_states_buffer = {};
};

namespace // Error
{
    thread_local std::string last_error;

    // OpenBW의 st.last_error 값 → 메시지. 원작 에러 번호 기반
    const char* DescribeBWError(int code) {
        switch (code) {
        case 60: return "no free position to place unit";  // 주석 없음, 코드 흐름으로 추정
        case 61: return "cannot create more units";
        case 62: return "unable to create unit";
        default: return nullptr;  // 0 또는 알 수 없는 코드
        }
    }

    void SetError(std::string msg) { last_error = std::move(msg); }

    // ctx가 쓸 수 있는 상태인지 검사. 실패 시 에러 메시지를 남기고 false
    bool CheckContext(const SCSim::Context* ctx, const char* func_name) {
        if (!ctx) {
            SetError(std::string(func_name) + ": ctx is null");
            return false;
        }
        if (ctx->broken) {
            SetError(std::string(func_name) + ": context is broken by a previous failure");
            return false;
        }
        if (!ctx->map_loaded) {
            SetError(std::string(func_name) + ": map not loaded");
            return false;
        }
        return true;
    }

    bool CheckPlayerRange(SCSim::Player owner, const char* func_name) {
        int32_t owner_int = static_cast<int32_t>(owner);
        if (owner_int < 0 || owner_int >= static_cast<int32_t>(SCSim::Player::kCount)) {
            SetError(std::string(func_name) + ": invalid owner");
            return false;
        }
        return true;
    }

    bool CheckActionPlayerRange(SCSim::Player owner, const char* func_name) {
        int32_t owner_int = static_cast<int32_t>(owner);
        if (owner_int < 0 || owner_int >= SCSim::kMaxActionPlayers) {
            SetError(std::string(func_name) + ": invalid owner");
            return false;
        }
        return true;
    }
}  // namespace

namespace // Snapshot
{
    // 경계 변환 규칙 (SCSimulatorTypes.h 상단 참고)
    // - size_t 인덱스 → uint32_t 축소. 상한 근거:
    //   · image/sprite index: object_container가 [0, max_size) 범위로만 부여 (하단 static_assert로 max_size <= UINT32_MAX 검증)
    //   · frame_index: frame_index_base + frame_index_offset(<= 16). base는 iscript playfram(uint16) /
    //     engframe(uint8) / engset(주 이미지 base + (프레임 수 & 0x7fff) * uint8)로만 설정 → 최악 약 840만
    // - 플래그 int → uint32_t: signed → unsigned 모듈러 변환(정의된 동작, 비트 보존)
    // - 그 외 int 필드는 int32_t로 변환 없음
    void FillImageData(const bwgame::image_t& image, SCSim::ImageData& out)
    {
        assert(image.frame_index <= std::numeric_limits<uint32_t>::max());

        out = {};
        out.index = static_cast<uint32_t>(image.index);
        out.sprite_index = static_cast<uint32_t>(image.sprite->index);
        out.image_type = static_cast<int32_t>(image.image_type->id);
        out.frame = static_cast<uint32_t>(image.frame_index);
        out.offset_x = image.offset.x;
        out.offset_y = image.offset.y;
        out.frozen_y_value = image.frozen_y_value;
        out.modifier = image.modifier;
        out.flags = static_cast<uint32_t>(image.flags);
        out.modifier_data1 = image.modifier_data1;
    }

    // first_image, image_count는 호출부 카운터(<= kMaxImages)
    void FillSpriteData(const bwgame::sprite_t& sprite, uint32_t first_image, uint32_t image_count,
        SCSim::SpriteData& out)
    {
        out = {};
		
		out.sprite_type = static_cast<int32_t>(sprite.sprite_type->id);
        out.index = static_cast<uint32_t>(sprite.index);
        out.owner = sprite.owner;
        out.elevation_level = sprite.elevation_level;
        out.x = sprite.position.x;
        out.y = sprite.position.y;
        out.first_image = first_image;
        out.image_count = image_count;
        out.flags = static_cast<uint32_t>(sprite.flags);
        out.visibility_flags = static_cast<uint32_t>(sprite.visibility_flags);
    }

    void FillUnit(const bwgame::action_functions& funcs, const bwgame::unit_t* u, SCSim::UnitData& out)
    {
        out = {};
        out.sprite_index = static_cast<uint32_t>(u->sprite->index);
        out.id = funcs.get_unit_id_32(u).raw_value;

        // 공개 헤더의 UnitIdToIndex가 OpenBW ID 형식(get_unit_id_32: index + 1 | generation << 11)과 일치하는지 검증
        assert(SCSim::UnitIdToIndex(out.id) == static_cast<uint32_t>(u->index));

        out.unit_type = static_cast<SCSim::UnitType>(u->unit_type->id);
        out.x = u->position.x;
        out.y = u->position.y;
        out.status_flags = static_cast<uint32_t>(u->status_flags);
        out.sprite_flags = static_cast<uint32_t>(u->sprite->flags);
        out.owner = u->owner;
        out.detected_flags = u->detected_flags;
    }
}  // namespace

namespace // Picking
{
    // 원작 클라이언트에서 클릭·드래그로 선택할 수 없는 유닛 타입
    bool IsSelectableUnitType(const bwgame::unit_t* u)
    {
        switch (u->unit_type->id)
        {
        case bwgame::UnitTypes::Terran_Nuclear_Missile:
        case bwgame::UnitTypes::Protoss_Scarab:
        case bwgame::UnitTypes::Spell_Disruption_Web:
        case bwgame::UnitTypes::Spell_Dark_Swarm:
        case bwgame::UnitTypes::Special_Upper_Level_Door:
        case bwgame::UnitTypes::Special_Right_Upper_Level_Door:
        case bwgame::UnitTypes::Special_Pit_Door:
        case bwgame::UnitTypes::Special_Right_Pit_Door:
            return false;
        default:
            return true;
        }
    }

    // viewer(0~7, 호출부에서 검사)가 화면에서 보고 선택할 수 있는 유닛인지
    bool IsSelectableByViewer(const bwgame::action_functions& funcs, const bwgame::unit_t* u, int32_t viewer)
    {
        if (!IsSelectableUnitType(u))
        {
            return false;
        }

        // 탑승·생산 중 등. 자기 유닛이라도 화면에 없으므로 소유자 검사보다 먼저
        if (funcs.s_hidden(u->sprite))
        {
            return false;
        }

        // 자기 유닛은 시야·탐지와 무관하게 보임
        if (u->owner == viewer)
        {
            return true;
        }

        // 안개
        if ((u->sprite->visibility_flags & (1 << viewer)) == 0)
        {
            return false;
        }

        // 미탐지 클로킹·버로우
        return !funcs.unit_is_undetected(u, viewer);
    }

    // Clickable 이미지들의 프레임 영역을 합친 사각형([from, to)) 안에 pos가 있는지
    // 원작과 같이 숨김 이미지도 포함
    bool IsInClickableBounds(const bwgame::action_functions& funcs, const bwgame::sprite_t* sprite, bwgame::xy pos)
    {
        bool has_bounds = false;
        bwgame::rect bounds = {};

        for (const bwgame::image_t* image : bwgame::ptr(sprite->images))
        {
            if (!funcs.i_flag(image, bwgame::image_t::flag_clickable))
            {
                continue;
            }

            const auto& frame = image->grp->frames.at(image->frame_index);
            const bwgame::xy from = funcs.get_image_map_position(image);
            const bwgame::xy to = from + bwgame::xy(static_cast<int>(frame.size.x), static_cast<int>(frame.size.y));

            if (!has_bounds)
            {
                bounds = { from, to };
                has_bounds = true;
                continue;
            }

            bounds.from.x = std::min(bounds.from.x, from.x);
            bounds.from.y = std::min(bounds.from.y, from.y);
            bounds.to.x = std::max(bounds.to.x, to.x);
            bounds.to.y = std::max(bounds.to.y, to.y);
        }

        return has_bounds && funcs.is_in_bounds(pos, bounds);
    }

    // pos에 그려지는 이미지 픽셀이 불투명한지 (화면에 보이는 픽셀 기준)
    // OpenBW ui의 image_has_data_at은 픽셀이 어긋나므로(일반 1px, 반전은 좌우 여백 차이만큼 추가) 따르지 않음
    bool IsImageOpaqueAt(const bwgame::action_functions& funcs, const bwgame::image_t* image, bwgame::xy pos)
    {
        const auto& frame = image->grp->frames.at(image->frame_index);
        const int width = static_cast<int>(frame.size.x);
        const int height = static_cast<int>(frame.size.y);

        // 반전·YFrozen이 이미 반영된 프레임 좌상단 기준
        const bwgame::xy local = pos - funcs.get_image_map_position(image);
        if (local.x < 0 || local.x >= width || local.y < 0 || local.y >= height)
        {
            return false;
        }

        // 화면 x → GRP 원본 x
        const bool flipped = funcs.i_flag(image, bwgame::image_t::flag_horizontally_flipped);
        const int target_x = flipped ? (width - 1 - local.x) : local.x;

        // 한 행의 RLE: 0x80 = 투명 구간, 0x40 = 한 색 반복(색 1바이트), 그 외 = 색 나열(길이만큼)
        // 구간 길이의 합이 width와 같음은 OpenBW read_grp가 보장
        constexpr uint8_t kTransparentRun = 0x80;
        constexpr uint8_t kRepeatRun = 0x40;

        size_t cursor = frame.line_data_offset.at(static_cast<size_t>(local.y));
        int run_end = 0;
        while (true)
        {
            const uint8_t op = frame.data_container.at(cursor);
            ++cursor;

            if ((op & kTransparentRun) != 0)
            {
                run_end += op & 0x7f;
                if (target_x < run_end)
                {
                    return false;
                }
            }
            else if ((op & kRepeatRun) != 0)
            {
                run_end += op & 0x3f;
                if (target_x < run_end)
                {
                    return true;
                }
                cursor += 1;
            }
            else
            {
                run_end += op;
                if (target_x < run_end)
                {
                    return true;
                }
                cursor += op;
            }
        }
    }

    // 유닛 하나(터렛은 별개 유닛)의 픽셀 판정
    bool IsUnitOpaqueAt(const bwgame::action_functions& funcs, const bwgame::unit_t* u, bwgame::xy pos)
    {
        if (!IsInClickableBounds(funcs, u->sprite, pos))
        {
            return false;
        }

        // 유닛 타입 플래그 0x100: OpenBW에는 이름이 없고 BWAPI에서는 AnimatedIdle
        // OpenBW ui는 이 플래그가 있으면 모든 Clickable 이미지를, 없으면 본체 이미지만 검사
        if (!funcs.ut_flag(u, bwgame::unit_type_t::flag_100))
        {
            const bwgame::image_t* main_image = u->sprite->main_image;
            return main_image && IsImageOpaqueAt(funcs, main_image, pos);
        }

        for (const bwgame::image_t* image : bwgame::ptr(u->sprite->images))
        {
            if (funcs.i_flag(image, bwgame::image_t::flag_clickable) && IsImageOpaqueAt(funcs, image, pos))
            {
                return true;
            }
        }
        return false;
    }

    // 본체 또는 터렛(시즈 탱크·골리앗 등)의 픽셀 판정
    bool IsUnitOrSubunitOpaqueAt(const bwgame::action_functions& funcs, const bwgame::unit_t* u, bwgame::xy pos)
    {
        return IsUnitOpaqueAt(funcs, u, pos) || (u->subunit && IsUnitOpaqueAt(funcs, u->subunit, pos));
    }

    // 그리기 순서 비교용 (클수록 앞). 순서: elevation → y(지상만) → 터렛 → sprite index
    // Content의 MakeSortKey와 같은 기준이어야 화면에서 앞에 보이는 유닛이 선택됨
    std::tuple<int, int, bool, size_t> MakePickDepthKey(const bwgame::sprite_t* sprite)
    {
        constexpr int kGroundElevationMax = 4;
        const int y = (sprite->elevation_level <= kGroundElevationMax) ? sprite->position.y : 0;
        const bool is_turret = (sprite->flags & bwgame::sprite_t::flag_turret) != 0;
        return { sprite->elevation_level, y, is_turret, sprite->index };
    }

    // pos에서 viewer가 클릭한 유닛 (없으면 nullptr). 비교 순서는 OpenBW ui의 select_get_unit_at과 동일
    // - 앞쪽 유닛의 픽셀이 불투명하면 앞쪽
    // - 앞쪽이 투명하면 뒤쪽의 불투명 여부와 무관하게 placement_size가 작은 쪽 (같으면 먼저 찾은 쪽)
    const bwgame::unit_t* PickUnit(const bwgame::action_functions& funcs, const bwgame::game_state& game,
        bwgame::xy pos, int32_t viewer)
    {
        constexpr int kSearchMargin = 32;

        // finder 박스는 이미지보다 작을 수 있으므로 여유를 두고 탐색
        bwgame::rect area = funcs.square_at(pos, kSearchMargin);
        area.to += bwgame::xy(game.max_unit_width, game.max_unit_height);

        const auto placement_area = [](const bwgame::unit_t* u)
            {
                return u->unit_type->placement_size.x * u->unit_type->placement_size.y;
            };

        const bwgame::unit_t* best = nullptr;
        for (const bwgame::unit_t* found : funcs.find_units_noexpand(area))
        {
            if (!IsInClickableBounds(funcs, found->sprite, pos))
            {
                continue;
            }

            // unit_finder_insert가 터렛을 넣지 않으므로 항상 본체지만, 터렛이 들어와도 본체를 선택하도록 방어
            const bwgame::unit_t* u = funcs.unit_main_unit(found);
            if (!u)
            {
                continue;
            }

            // 보이지 않는 유닛이 아래 비교에 끼어들어 보이는 유닛을 가리지 않도록 먼저 거름
            if (!IsSelectableByViewer(funcs, u, viewer))
            {
                continue;
            }

            if (!best)
            {
                best = u;
                continue;
            }

            const bool is_front = MakePickDepthKey(u->sprite) > MakePickDepthKey(best->sprite);
            const bwgame::unit_t* front = is_front ? u : best;
            if (IsUnitOrSubunitOpaqueAt(funcs, front, pos))
            {
                best = front;
                continue;
            }

            if (placement_area(u) < placement_area(best))
            {
                best = u;
            }
        }
        return best;
    }
}  // namespace

extern "C" {
    const char* SCSim_GetLastError() 
    {
        return last_error.c_str();
    }

    SCSim::Context* SCSim_Create(const char* mpq_dir)
    {
        if (!mpq_dir) {
            SetError("SCSim_Create: mpq_dir is null");
            return nullptr;
        }
        try {
            return new SCSim::Context(mpq_dir);
        }
        catch (const std::exception& e) {
            SetError(std::string("SCSim_Create: ") + e.what());
        }
        catch (...) {
            SetError("SCSim_Create: unknown exception");
        }
        return nullptr;
    }

    void SCSim_Destroy(SCSim::Context* ctx) {
        delete ctx;  // nullptr이면 아무것도 하지 않음
    }

    bool SCSim_LoadMap(SCSim::Context* ctx, const char* map_path, bool create_map_units)
    {
        if (!ctx || !map_path)
        {
            SetError("SCSim_LoadMap: ctx or map_path is null");
            return false;
        }
        if (ctx->broken)
        {
            SetError("SCSim_LoadMap: context is broken by a previous failure");
            return false;
        }
        if (ctx->map_loaded)
        {
            SetError("SCSim_LoadMap: map already loaded for this context");
            return false;
        }

        try
        {
            auto& player_st = ctx->sim.st();

            bwgame::game_load_functions load(player_st);
            load.load_map_file(map_path, [&]()
                {
                    // DIM 청크를 읽은 직후, 타일·지역 생성 전에 호출됨
                    // OpenBW는 크기 상한을 검사하지 않고, 256 초과 시 tile_region_index 범위 밖에 씀
                    const size_t map_width_megatile = player_st.game->map_tile_width;
                    const size_t map_height_megatile = player_st.game->map_tile_height;
                    constexpr size_t kMaxMegatiles = static_cast<size_t>(SCSim::kMaxMapMegatiles);
                    if (map_width_megatile > kMaxMegatiles || map_height_megatile > kMaxMegatiles)
                    {
                        throw std::runtime_error("map size " + std::to_string(map_width_megatile) + "x" + std::to_string(map_height_megatile) +
                            " exceeds " + std::to_string(SCSim::kMaxMapMegatiles) + "x" + std::to_string(SCSim::kMaxMapMegatiles) + " tiles");
                    }

                    load.setup_info.create_no_units = !create_map_units;
                });

            // COLR 청크는 setup_f 이후에 읽히므로 로드가 끝난 뒤 검사
            // 범위 밖 값은 저장만 될 뿐 메모리를 손상시키지 않으므로 사후 검사로 충분
            for (size_t i = 0; i < player_st.players.size(); ++i)
            {
                const int color = player_st.players[i].color;
                if (color < 0 || color >= SCSim::kMaxPlayerColors)
                {
                    SetError("SCSim_LoadMap: player " + std::to_string(i) + " color " + std::to_string(color) +
                        " is out of 1.16.1 range (0~" + std::to_string(SCSim::kMaxPlayerColors - 1) + ")");
                    ctx->broken = true;
                    return false;
                }
            }

            ctx->map_loaded = true;
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_LoadMap: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_LoadMap: unknown exception");
        }

        ctx->broken = true;
        return false;
    }

    int32_t SCSim_GetSpriteTypes(SCSim::Context* ctx, const SCSim::SpriteTypeData** out)
    {
        if (!out)
        {
            SetError("SCSim_GetSpriteTypes: out is null");
            return -1;
        }
        *out = nullptr;
        if (!CheckContext(ctx, "SCSim_GetSpriteTypes"))
        {
            return -1;
        }

        // sprites.dat 로더(load_sprites_dat)의 개수는 함수 지역 상수라 static_assert 불가 → 런타임 검사
        const auto& sprite_types = ctx->sim.st().global->sprite_types.vec;
        if (sprite_types.size() != static_cast<size_t>(SCSim::kMaxSpriteTypes))
        {
            SetError("SCSim_GetSpriteTypes: unexpected sprite type count " + std::to_string(sprite_types.size()));
            return -1;
        }

        // 불변 데이터의 단순 값 복사라 예외·부분 진행 상태가 없음. 517 × 12B라 매 호출 복사해도 부담 없음
        for (size_t i = 0; i < sprite_types.size(); ++i)
        {
            const bwgame::sprite_type_t& src = sprite_types[i];
            SCSim::SpriteTypeData& dst = ctx->sprite_type_buffer[i];
            dst = {};
            dst.health_bar_size = src.health_bar_size;
            dst.selection_circle = src.selection_circle;
            dst.selection_circle_vpos = src.selection_circle_vpos;
        }

        *out = ctx->sprite_type_buffer.data();
        return SCSim::kMaxSpriteTypes;
    }

    uint32_t SCSim_CreateUnit(SCSim::Context* ctx, SCSim::UnitType unit_type, SCSim::Player owner, int32_t x, int32_t y)
    {
        if (!CheckContext(ctx, "SCSim_CreateUnit"))
        {
            return SCSim::kInvalidUnitId;
        }
        if (static_cast<int32_t>(unit_type) < 0 ||
            static_cast<int32_t>(unit_type) >= static_cast<int32_t>(SCSim::UnitType::kCount))
        {
            SetError("SCSim_CreateUnit: invalid unit_type " + std::to_string(static_cast<int32_t>(unit_type)));
            return SCSim::kInvalidUnitId;
        }
        if (!CheckPlayerRange(owner, "SCSim_CreateUnit"))
        {
            return SCSim::kInvalidUnitId;
        }

        auto& st = ctx->sim.st();
        bwgame::action_functions funcs(st, ctx->action_st);
        const bwgame::unit_type_t* type = nullptr;

        // 1단계: 타입 조회와 사전 검사. 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            type = funcs.get_unit_type(static_cast<bwgame::UnitTypes>(unit_type));

            // trigger_create_unit이 last_error 없이 조용히 nullptr을 반환하는 경로를 미리 막음
            constexpr int kStareditPlaceable = 2;
            if ((type->staredit_availability_flags & kStareditPlaceable) == 0)
            {
                SetError("SCSim_CreateUnit: unit type " + std::to_string(static_cast<int32_t>(unit_type)) +
                    " is not placeable");
                return SCSim::kInvalidUnitId;
            }
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_CreateUnit: ") + e.what());
            return SCSim::kInvalidUnitId;
        }
        catch (...)
        {
            SetError("SCSim_CreateUnit: unknown exception");
            return SCSim::kInvalidUnitId;
        }

        // 2단계: 실제 생성. 도중 예외는 절반만 진행된 상태일 수 있으므로 broken
        try
        {
            st.last_error = 0;  // 이전 실패의 흔적 제거
            bwgame::unit_t* u = funcs.trigger_create_unit(type, { x, y }, static_cast<int>(owner));

            if (!u)
            {
                const char* reason = DescribeBWError(st.last_error);
                if (!reason)
                {
                    // last_error 없는 실패: 건물 배치 불가 또는 place_completed_unit 실패(유닛은 kill_unit 처리됨)
                    reason = funcs.ut_building(type)
                        ? "building placement blocked or no space"
                        : "no space to place unit";
                }
                SetError(std::string("SCSim_CreateUnit: ") + reason);
                return SCSim::kInvalidUnitId;
            }

            return funcs.get_unit_id_32(u).raw_value;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_CreateUnit: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_CreateUnit: unknown exception");
        }

        ctx->broken = true;
        return SCSim::kInvalidUnitId;
    }

    bool SCSim_NextFrame(SCSim::Context* ctx) {
        if (!CheckContext(ctx, "SCSim_NextFrame")) {
            return false;
        }

        try {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
            funcs.next_frame();
            return true;
        }
        catch (const std::exception& e) {
            SetError(std::string("SCSim_NextFrame: ") + e.what());
        }
        catch (...) {
            SetError("SCSim_NextFrame: unknown exception");
        }
        ctx->broken = true;
        return false;
    }

    int32_t SCSim_GetCurrentFrame(const SCSim::Context* ctx)
    {
        if (!ctx || !ctx->map_loaded) {
            SetError("SCSim_GetCurrentFrame: ctx is null or map not loaded");
            return -1;
        }
        return static_cast<int32_t>(ctx->sim.st().current_frame);
    }

    int32_t SCSim_Select(SCSim::Context* ctx, SCSim::Player owner, const uint32_t* unit_ids, int32_t count)
    {
        if (!CheckContext(ctx, "SCSim_Select"))
        {
            return -1;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_Select"))
        {
            return -1;
        }
        if (count < 0 || count > SCSim::kMaxSelection)
        {
            SetError("SCSim_Select: count must be 0~" + std::to_string(SCSim::kMaxSelection));
            return -1;
        }
        if (count > 0 && !unit_ids)
        {
            SetError("SCSim_Select: unit_ids is null");
            return -1;
        }

        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
            const int owner_int = static_cast<int>(owner);

            // OpenBW selection 원소와 같은 타입 (용량 kMaxSelection). count 상한은 위에서 보장
            decltype(ctx->action_st.selection)::value_type units;
            for (const uint32_t* it = unit_ids; it != unit_ids + count; ++it)
            {
                units.push_back(funcs.get_unit(bwgame::unit_id_32(*it)));  // 사망·세대 불일치면 nullptr
            }

            // 정제는 Content 책임. OpenBW는 nullptr·핵미사일·숨김 유닛만 거르고,
            // 다중 선택 검사는 두 번째 원소부터만 적용함 (첫 원소가 건물이면 혼합 선택이 생길 수 있음)
            funcs.action_select(owner_int, units);

            int32_t selected = 0;
            for (bwgame::unit_t* u : funcs.selected_units(owner_int))
            {
                (void)u;
                ++selected;
            }
            return selected;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Select: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_Select: unknown exception");
        }
        return -1;  // 선택 목록만 건드리므로 broken 처리 안 함
    }

    int32_t SCSim_GetSelection(SCSim::Context* ctx, SCSim::Player owner, const uint32_t** out_unit_ids)
    {
        if (!out_unit_ids)
        {
            SetError("SCSim_GetSelection: out_unit_ids is null");
            return -1;
        }
        *out_unit_ids = nullptr;
        if (!CheckContext(ctx, "SCSim_GetSelection"))
        {
            return -1;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_GetSelection"))
        {
            return -1;
        }

        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
            auto& buffer = ctx->selection_buffers[static_cast<size_t>(owner)];  // 범위는 CheckActionPlayerRange로 보장

            uint32_t* out = buffer.data();
            uint32_t* const out_end = out + buffer.size();
            int32_t count = 0;
            // selected_units: 죽었지만 아직 목록에 남은 포인터를 걸러내는 필터 범위
            for (bwgame::unit_t* u : funcs.selected_units(static_cast<int>(owner)))
            {
                // OpenBW selection 용량 = 버퍼 크기라 넘칠 수 없지만, 버퍼 쓰기 전에 확인
                if (out == out_end)
                {
                    SetError("SCSim_GetSelection: selection buffer overflow");
                    return -1;
                }
                *out++ = funcs.get_unit_id_32(u).raw_value;
                ++count;
            }

            *out_unit_ids = buffer.data();
            return count;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_GetSelection: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_GetSelection: unknown exception");
        }
        return -1;  // 읽기 전용이므로 broken 처리 안 함
    }

    bool SCSim_GetSelectInfo(SCSim::Context* ctx, SCSim::Player viewer, const uint32_t* unit_ids, int32_t count, uint32_t* out_flags)
    {
        if (!CheckContext(ctx, "SCSim_GetSelectInfo"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(viewer, "SCSim_GetSelectInfo"))
        {
            return false;
        }
        if (count < 0 || count > SCSim::kMaxUnits)
        {
            SetError("SCSim_GetSelectInfo: count must be 0~" + std::to_string(SCSim::kMaxUnits));
            return false;
        }
        if (count > 0 && (!unit_ids || !out_flags))
        {
            SetError("SCSim_GetSelectInfo: unit_ids or out_flags is null");
            return false;
        }

        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);

            uint32_t* out = out_flags;
            for (const uint32_t* it = unit_ids; it != unit_ids + count; ++it, ++out)
            {
                // 사망·세대 불일치면 nullptr
                const bwgame::unit_t* u = funcs.get_unit(bwgame::unit_id_32(*it));
                if (!u)
                {
                    *out = SCSim::SelectInfoFlags::None;
                    continue;
                }

                uint32_t flags = SCSim::SelectInfoFlags::Valid;
                if (funcs.unit_can_be_multi_selected(u))
                {
                    flags |= SCSim::SelectInfoFlags::MultiSelectable;
                }
                if (IsSelectableByViewer(funcs, u, static_cast<int32_t>(viewer)))
                {
                    flags |= SCSim::SelectInfoFlags::SelectableByViewer;
                }
                *out = flags;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_GetSelectInfo: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_GetSelectInfo: unknown exception");
        }
        return false;
    }

    bool SCSim_Order(SCSim::Context* ctx, SCSim::Player owner, SCSim::OrderType order_type, int32_t x, int32_t y,
        uint32_t target_unit_id, SCSim::UnitType target_unit_type, bool queue)
    {
        if (!CheckContext(ctx, "SCSim_Order"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_Order"))
        {
            return false;
        }

        // 범위 검사. OpenBW 예외에 맡기면 메시지가 내부 문구가 되므로 직접 거름
        const int32_t order_value = static_cast<int32_t>(order_type);
        if (order_value < 0 || order_value >= static_cast<int32_t>(SCSim::OrderType::kCount))
        {
            SetError("SCSim_Order: invalid order_type " + std::to_string(order_value));
            return false;
        }
        const int32_t target_type_value = static_cast<int32_t>(target_unit_type);
        if (target_type_value < 0 || target_type_value > static_cast<int32_t>(SCSim::UnitType::None))
        {
            SetError("SCSim_Order: invalid target_unit_type " + std::to_string(target_type_value));
            return false;
        }

        bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
        const bwgame::order_type_t* order = nullptr;
        bwgame::unit_t* target = nullptr;
        const bwgame::unit_type_t* target_type = nullptr;

        // 1단계: 인자 해석. 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            order = funcs.get_order_type(static_cast<bwgame::Orders>(order_type));

            if (target_unit_id != SCSim::kInvalidUnitId)
            {
                target = funcs.get_unit(bwgame::unit_id_32(target_unit_id));
                if (!target)
                {
                    SetError("SCSim_Order: target unit not found " + std::to_string(target_unit_id));
                    return false;
                }
            }

            // None(228)은 OpenBW get_unit_type이 예외를 던지므로 조회하지 않음
            if (target_unit_type != SCSim::UnitType::None)
            {
                target_type = funcs.get_unit_type(static_cast<bwgame::UnitTypes>(target_unit_type));
            }
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Order: ") + e.what());
            return false;
        }
        catch (...)
        {
            SetError("SCSim_Order: unknown exception");
            return false;
        }

        // 2단계: 실제 명령. 도중 실패 시 일부 유닛만 명령을 받았을 수 있음
        try
        {
            if (!funcs.action_order(static_cast<int>(owner), order, { x, y }, target, target_type, queue))
            {
                SetError("SCSim_Order: order rejected by simulation");
                return false;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Order: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_Order: unknown exception");
        }

        ctx->broken = true;
        return false;
    }

    bool SCSim_RightClick(SCSim::Context* ctx, SCSim::Player owner, int32_t x, int32_t y,
        uint32_t target_unit_id, SCSim::UnitType target_unit_type, bool queue)
    {
        if (!CheckContext(ctx, "SCSim_RightClick"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_RightClick"))
        {
            return false;
        }

        const int32_t target_type_value = static_cast<int32_t>(target_unit_type);
        if (target_type_value < 0 || target_type_value > static_cast<int32_t>(SCSim::UnitType::None))
        {
            SetError("SCSim_RightClick: invalid target_unit_type " + std::to_string(target_type_value));
            return false;
        }

        bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
        bwgame::unit_t* target = nullptr;
        const bwgame::unit_type_t* target_type = nullptr;

        // 1단계: 인자 해석. 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            if (target_unit_id != SCSim::kInvalidUnitId)
            {
                target = funcs.get_unit(bwgame::unit_id_32(target_unit_id));
                if (!target)
                {
                    SetError("SCSim_RightClick: target unit not found " + std::to_string(target_unit_id));
                    return false;
                }
            }

            // None(228)은 OpenBW get_unit_type이 예외를 던지므로 조회하지 않음
            if (target_unit_type != SCSim::UnitType::None)
            {
                target_type = funcs.get_unit_type(static_cast<bwgame::UnitTypes>(target_unit_type));
            }
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_RightClick: ") + e.what());
            return false;
        }
        catch (...)
        {
            SetError("SCSim_RightClick: unknown exception");
            return false;
        }

        // 2단계: 실제 명령. 도중 실패 시 일부 유닛만 명령을 받았을 수 있음
        try
        {
            if (!funcs.action_default_order(static_cast<int>(owner), { x, y }, target, target_type, queue))
            {
                SetError("SCSim_RightClick: order rejected by simulation");
                return false;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_RightClick: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_RightClick: unknown exception");
        }

        ctx->broken = true;
        return false;
    }

    bool SCSim_Build(SCSim::Context* ctx, SCSim::Player owner, SCSim::OrderType order_type,
        SCSim::UnitType unit_type, uint32_t tile_x, uint32_t tile_y)
    {
        if (!CheckContext(ctx, "SCSim_Build"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_Build"))
        {
            return false;
        }

        // 건설 오더 화이트리스트. CTFCOP2는 OpenBW 미구현(실행 시 예외)이라 제외
        switch (order_type)
        {
        case SCSim::OrderType::PlaceBuilding:
        case SCSim::OrderType::PlaceProtossBuilding:
        case SCSim::OrderType::CreateProtossBuilding:
        case SCSim::OrderType::DroneStartBuild:
        case SCSim::OrderType::PlaceAddon:
        case SCSim::OrderType::BuildNydusExit:
        case SCSim::OrderType::BuildingLand:
            break;
        default:
            SetError("SCSim_Build: order_type " + std::to_string(static_cast<int32_t>(order_type)) +
                " is not a supported build order");
            return false;
        }

        const int32_t unit_type_value = static_cast<int32_t>(unit_type);
        if (unit_type_value < 0 || unit_type_value >= static_cast<int32_t>(SCSim::UnitType::kCount))
        {
            SetError("SCSim_Build: invalid unit_type " + std::to_string(unit_type_value));
            return false;
        }

        auto& st = ctx->sim.st();

        // 큰 값은 int(32 * tile)에서 오버플로 → 먼저 막음
        if (st.game->map_tile_width <= static_cast<size_t>(tile_x) ||
            st.game->map_tile_height <= static_cast<size_t>(tile_y))
        {
            SetError("SCSim_Build: tile (" + std::to_string(tile_x) + ", " + std::to_string(tile_y) +
                ") is out of map bounds");
            return false;
        }

        bwgame::action_functions funcs(st, ctx->action_st);
        const bwgame::order_type_t* order = nullptr;
        const bwgame::unit_type_t* type = nullptr;

        // 1단계: 인자 해석. 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            if (!funcs.get_single_selected_unit(static_cast<int>(owner)))
            {
                SetError("SCSim_Build: selection must be exactly one unit");
                return false;
            }
            order = funcs.get_order_type(static_cast<bwgame::Orders>(order_type));
            type = funcs.get_unit_type(static_cast<bwgame::UnitTypes>(unit_type));
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Build: ") + e.what());
            return false;
        }
        catch (...)
        {
            SetError("SCSim_Build: unknown exception");
            return false;
        }

        // 2단계: 실제 명령. true는 수락일 뿐 배치 성공을 뜻하지 않음
        try
        {
            const bwgame::xy_t<size_t> tile_pos(static_cast<size_t>(tile_x), static_cast<size_t>(tile_y));
            if (!funcs.action_build(static_cast<int>(owner), order, type, tile_pos))
            {
                SetError("SCSim_Build: selected unit cannot receive this build order");
                return false;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Build: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_Build: unknown exception");
        }

        ctx->broken = true;
        return false;
    }

    bool SCSim_Liftoff(SCSim::Context* ctx, SCSim::Player owner)
    {
        if (!CheckContext(ctx, "SCSim_Liftoff"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_Liftoff"))
        {
            return false;
        }

        bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
        bwgame::xy pos;

        // 1단계: 대상 확인. 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            const bwgame::unit_t* u = funcs.get_single_selected_unit(static_cast<int>(owner));
            if (!u)
            {
                SetError("SCSim_Liftoff: selection must be exactly one unit");
                return false;
            }

            // 게임 규칙 검사: action_liftoff는 통과시키지만 다음 프레임 order_BuildingLiftoff가 조용히 무시하는 경우
            if (!funcs.ut_flying_building(u))
            {
                SetError("SCSim_Liftoff: selected unit cannot lift off");
                return false;
            }
            if (!funcs.u_grounded_building(u))
            {
                SetError("SCSim_Liftoff: selected unit is not a grounded building");
                return false;
            }

            // 원작 Lift 액션의 좌표 = 건물 자신의 위치
            pos = u->sprite->position;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Liftoff: ") + e.what());
            return false;
        }
        catch (...)
        {
            SetError("SCSim_Liftoff: unknown exception");
            return false;
        }

        // 2단계: 실제 명령
        try
        {
            // 건설·연구·업그레이드 중이거나 명령을 받을 수 없는 상태(다른 소유자·무력화 등)면 false
            if (!funcs.action_liftoff(static_cast<int>(owner), pos))
            {
                SetError("SCSim_Liftoff: selected unit cannot receive liftoff order");
                return false;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_Liftoff: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_Liftoff: unknown exception");
        }

        ctx->broken = true;
        return false;
    }

    int32_t SCSim_GetUnits(SCSim::Context* ctx, const SCSim::UnitData** out_units)
    {
        if (!out_units)
        {
            SetError("SCSim_GetUnits: out_units is null");
            return -1;
        }
        *out_units = nullptr;
        if (!CheckContext(ctx, "SCSim_GetUnits"))
        {
            return -1;
        }

        try
        {
            auto& st = ctx->sim.st();
            bwgame::action_functions funcs(st, ctx->action_st);

            SCSim::UnitData* out = ctx->units.data();
            SCSim::UnitData* const out_end = out + ctx->units.size();
            bool overflow = false;
            int32_t count = 0;
            auto append = [&](bwgame::unit_t* u)
                {
                    // 유닛 컨테이너 상한 = 버퍼 크기라 넘칠 수 없지만, 버퍼 쓰기 전에 확인
                    if (out == out_end)
                    {
                        overflow = true;
                        return;
                    }
                    FillUnit(funcs, u, *out++);
                    ++count;
                };
            for (bwgame::unit_t* u : bwgame::ptr(st.visible_units))
            {
                append(u);
            }
            for (bwgame::unit_t* u : bwgame::ptr(st.hidden_units))
            {
                append(u);
            }

            if (overflow)
            {
                SetError("SCSim_GetUnits: unit buffer overflow");
                return -1;
            }

            *out_units = ctx->units.data();
            return count;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_GetUnits: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_GetUnits: unknown exception");
        }
        return -1;
    }

    int32_t SCSim_FindUnitsInRect(SCSim::Context* ctx, int32_t left, int32_t top,
        int32_t right, int32_t bottom, const uint32_t** out_unit_ids)
    {
        if (!out_unit_ids)
        {
            SetError("SCSim_FindUnitsInRect: out_unit_ids is null");
            return -1;
        }
        *out_unit_ids = nullptr;
        if (!CheckContext(ctx, "SCSim_FindUnitsInRect"))
        {
            return -1;
        }
        if (left > right || top > bottom)
        {
            SetError("SCSim_FindUnitsInRect: invalid rect (" + std::to_string(left) + ", " + std::to_string(top)
                + ") - (" + std::to_string(right) + ", " + std::to_string(bottom) + ")");
            return -1;
        }

        // 조회 전용 — 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);

            uint32_t* out = ctx->found_unit_ids.data();
            uint32_t* const out_end = out + ctx->found_unit_ids.size();
            int32_t count = 0;

            // 원작 드래그 선택과 동일하게 expand 버전 사용 (좁은 영역에서 큰 유닛 누락 방지)
            // 탐색 중 finder 수정 금지 — 루프 안에서는 ID 기록만 함
            for (bwgame::unit_t* u : funcs.find_units({ { left, top }, { right, bottom } }))
            {
                // finder 원소 수 ≤ 유닛 컨테이너 상한 = 버퍼 크기라 넘칠 수 없지만, 버퍼 쓰기 전에 확인
                if (out == out_end)
                {
                    SetError("SCSim_FindUnitsInRect: buffer overflow");
                    return -1;
                }
                *out++ = funcs.get_unit_id_32(u).raw_value;
                ++count;
            }

            *out_unit_ids = ctx->found_unit_ids.data();
            return count;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_FindUnitsInRect: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_FindUnitsInRect: unknown exception");
        }
        return -1;
    }

    bool SCSim_PickUnitAt(SCSim::Context* ctx, SCSim::Player viewer, int32_t x, int32_t y, uint32_t* out_unit_id)
    {
        if (!out_unit_id)
        {
            SetError("SCSim_PickUnitAt: out_unit_id is null");
            return false;
        }
        *out_unit_id = SCSim::kInvalidUnitId;
        if (!CheckContext(ctx, "SCSim_PickUnitAt"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(viewer, "SCSim_PickUnitAt"))
        {
            return false;
        }

        // 조회 전용 — 상태를 건드리지 않으므로 실패해도 broken 아님
        try
        {
            const bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
            const bwgame::game_state& game = *ctx->sim.st().game;

            // 맵 밖은 대상 없음 (실패 아님)
            if (x < 0 || y < 0 || static_cast<size_t>(x) >= game.map_width || static_cast<size_t>(y) >= game.map_height)
            {
                return true;
            }

            const bwgame::unit_t* u = PickUnit(funcs, game, bwgame::xy(x, y), static_cast<int32_t>(viewer));
            if (u)
            {
                *out_unit_id = funcs.get_unit_id_32(u).raw_value;
            }
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_PickUnitAt: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_PickUnitAt: unknown exception");
        }
        return false;
    }

    bool SCSim_GetUnitVitals(SCSim::Context* ctx, uint32_t unit_id, SCSim::UnitVitals* out)
    {
        if (!CheckContext(ctx, "SCSim_GetUnitVitals"))
        {
            return false;
        }
        if (!out)
        {
            SetError("SCSim_GetUnitVitals: out is null");
            return false;
        }
        *out = {};

        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);

            // 사망·세대 불일치면 nullptr. hidden 유닛도 조회됨
            const bwgame::unit_t* u = funcs.get_unit(bwgame::unit_id_32(unit_id));
            if (!u)
            {
                SetError("SCSim_GetUnitVitals: invalid or dead unit_id " + std::to_string(unit_id));
                return false;
            }

            // fp8 raw는 fixed_point 내부에서 32비트로 부호 확장된 값만 가짐 → int32_t 축소 안전
            out->hp.raw = static_cast<int32_t>(u->hp.raw_value);
            out->max_visible_hp = funcs.max_visible_hp(u);
            out->shield.raw = static_cast<int32_t>(u->shield_points.raw_value);
            out->max_shield = u->unit_type->shield_points;
            out->energy.raw = static_cast<int32_t>(u->energy.raw_value);
            out->max_energy.raw = static_cast<int32_t>(funcs.unit_max_energy(u).raw_value);
            out->remove_timer = u->remove_timer;
            out->default_remove_timer = funcs.default_remove_timer(u);

            uint32_t flags = SCSim::UnitVitalsFlags::None;
            if (u->unit_type->has_shield)
            {
                flags |= SCSim::UnitVitalsFlags::HasShield;
            }
            if (funcs.ut_has_energy(u))
            {
                flags |= SCSim::UnitVitalsFlags::HasEnergy;
            }
            out->flags = flags;
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_GetUnitVitals: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_GetUnitVitals: unknown exception");
        }
        *out = {};
        return false;
    }

    bool SCSim_GetSprites(SCSim::Context* ctx, SCSim::SpriteSnapshot* out)
    {
        if (!CheckContext(ctx, "SCSim_GetSprites"))
        {
            return false;
        }
        if (out == nullptr)
        {
            SetError("SCSim_GetSprites: out is null");
            return false;
        }
        *out = {};

        try
        {
            const bwgame::state& st = ctx->sim.st();

            size_t sprite_count = 0;
            size_t image_count = 0;

            // 살아 있는 스프라이트는 숨김 여부와 관계없이 정확히 한 타일 라인에 들어 있음
            for (const auto& line : st.sprites_on_tile_line)
            {
                for (const bwgame::sprite_t& sprite : line)
                {
                    // 컨테이너 상한 = 버퍼 크기라 넘칠 수 없지만, 버퍼 쓰기 전에 확인
                    if (sprite_count >= ctx->sprite_buffer.size())
                    {
                        SetError("SCSim_GetSprites: sprite buffer overflow");
                        return false;
                    }

                    const size_t first_image = image_count;
                    for (const bwgame::image_t& image : sprite.images)
                    {
                        if (image_count >= ctx->image_buffer.size())
                        {
                            SetError("SCSim_GetSprites: image buffer overflow");
                            return false;
                        }
                        FillImageData(image, ctx->image_buffer[image_count]);
                        ++image_count;
                    }

                    // 카운터는 버퍼 크기(kMaxSprites / kMaxImages)로 상한이 보장되어 32비트 축소가 안전함
                    FillSpriteData(sprite, static_cast<uint32_t>(first_image),
                        static_cast<uint32_t>(image_count - first_image), ctx->sprite_buffer[sprite_count]);
                    ++sprite_count;
                }
            }

            out->sprites = ctx->sprite_buffer.data();
            out->images = ctx->image_buffer.data();
            out->sprite_count = static_cast<int32_t>(sprite_count);
            out->image_count = static_cast<int32_t>(image_count);
            return true;
        }
        catch (const std::exception& e)
        {
            SetError(std::string("SCSim_GetSprites: ") + e.what());
        }
        catch (...)
        {
            SetError("SCSim_GetSprites: unknown exception");
        }
        return false;
    }

    int32_t SCSim_GetPlayers(SCSim::Context* ctx, const SCSim::PlayerData** out_players)
    {
        if (!out_players)
        {
            SetError("SCSim_GetPlayers: out_players is null");
            return -1;
        }
        *out_players = nullptr;
        if (!CheckContext(ctx, "SCSim_GetPlayers"))
        {
            return -1;
        }

        // 단순 값 복사라 예외·부분 진행 상태가 없음 (player_buffer 크기 = players 크기, Context에서 보장)
        const auto& st = ctx->sim.st();
        const auto& players = st.players;
        for (size_t i = 0; i < players.size(); ++i)
        {
            ctx->player_buffer[i] = {};
            ctx->player_buffer[i].color = players[i].color;
            ctx->player_buffer[i].minerals = st.current_minerals[i];
            ctx->player_buffer[i].gas = st.current_gas[i];
            for (size_t j = 0; j < st.alliances[i].size(); ++j)
            {
                ctx->player_buffer[i].alliances[j] = st.alliances[i][j];
            }
        }

        *out_players = ctx->player_buffer.data();
        return static_cast<int32_t>(players.size());  // 12 (Player::kCount, 하단 static_assert)
    }

    bool SCSim_SetAlliances(SCSim::Context* ctx, SCSim::Player owner, const int32_t* alliances, int32_t count)
    {
        if (!CheckContext(ctx, "SCSim_SetAlliances"))
        {
            return false;
        }
        if (!CheckActionPlayerRange(owner, "SCSim_SetAlliances"))	// 명령 주체 0~7
        {
            return false;
        }
        if (!alliances || count != static_cast<int32_t>(SCSim::Player::kCount))
        {
            SetError("SCSim_SetAlliances: alliances is null or count != 12");
            return false;
        }
        // TODO: 동맹 설정 허용 여부 검사 (게임 설정 데이터 미노출로 보류)
        //  - 원작은 맵·게임 설정으로 동맹 변경 자체를 잠그거나(UMS 고정 동맹 등), 동맹 승리(AlliedVictory) 사용을 막을 수 있음
        //  - 현재는 값 범위(0~2)와 자기 자신·중립(11) 항목만 검사
        //  - 설정 데이터(게임 타입, 동맹 잠금, 동맹 승리 허용 여부)를 노출한 뒤 여기서 거부하도록 확장할 것
        const auto& cur = ctx->sim.st().alliances[static_cast<size_t>(owner)];
        std::array<int, 12> arr = {};
        for (size_t i = 0; i < arr.size(); ++i)
        {
            const int32_t v = alliances[i];
            if (v < static_cast<int32_t>(SCSim::AllianceState::Enemy) || v > static_cast<int32_t>(SCSim::AllianceState::AlliedVictory))
            {
                SetError("SCSim_SetAlliances: invalid alliance value " + std::to_string(v) + " at " + std::to_string(i));
                return false;
            }
            // 게임 규칙: 자기 자신·중립 플레이어와의 관계는 바꿀 수 없음 (OpenBW는 검사하지 않음 — 자신을 적으로 두면 아군끼리 공격)
            const bool locked = (i == static_cast<size_t>(owner)) || (i == static_cast<size_t>(SCSim::Player::Neutral));
            if (locked && v != cur[i])
            {
                SetError("SCSim_SetAlliances: cannot change alliance with self or neutral player");
                return false;
            }
            arr[i] = v;
        }

        try
        {
            bwgame::action_functions funcs(ctx->sim.st(), ctx->action_st);
            funcs.action_set_alliances(static_cast<int>(owner), arr);
            return true;
        }
        catch (const std::exception& e)
        {
            ctx->broken = true;	// 행 교체 후 대상 해제 도중 실패 → 상태 불일치
            SetError(std::string("SCSim_SetAlliances: ") + e.what());
        }
        catch (...)
        {
            ctx->broken = true;
            SetError("SCSim_SetAlliances: unknown exception");
        }
        return false;
    }

    bool SCSim_Debug_SetResources(SCSim::Context* ctx, SCSim::Player owner, int32_t minerals, int32_t gas)
    {
        if (!CheckContext(ctx, "SCSim_Debug_SetResources"))
        {
            return false;
        }
        // 맵 트리거 Set Resources와 같은 범위(0~7)
        if (!CheckActionPlayerRange(owner, "SCSim_Debug_SetResources"))
        {
            return false;
        }
        // 음수는 OpenBW 내부의 비용 비교(<)를 왜곡시키므로 거부
        if (minerals < 0 || gas < 0)
        {
            SetError("SCSim_Debug_SetResources: resources must not be negative");
            return false;
        }

        // 맵 트리거 Set Resources(Set To)와 동일: 현재 보유량과 누적 채취량을 같은 값으로 설정
        // 단순 값 대입이라 예외·부분 진행 상태가 없음
        auto& st = ctx->sim.st();
        const size_t p = static_cast<size_t>(owner);
        st.current_minerals[p] = minerals;
        st.total_minerals_gathered[p] = minerals;
        st.current_gas[p] = gas;
        st.total_gas_gathered[p] = gas;
        return true;
    }

    bool SCSim_GetMegatileStates(SCSim::Context* ctx, const SCSim::MegatileState** out_megatile_states, uint32_t* out_width_megatile, uint32_t* out_height_megatile)
    {
        if (!out_megatile_states || !out_width_megatile || !out_height_megatile)
        {
            SetError("SCSim_GetMegatileStates: out_megatile_states, out_width_megatile or out_height_megatile is null");
            return false;
        }
        *out_megatile_states = nullptr;
        *out_width_megatile = 0;
        *out_height_megatile = 0;
        if (!CheckContext(ctx, "SCSim_GetMegatileStates"))
        {
            return false;
        }

        // 단순 값 복사라 예외·부분 진행 상태가 없음
        const auto& st = ctx->sim.st();
        const size_t width = st.game->map_tile_width;
        const size_t height = st.game->map_tile_height;

        // 크기 상한은 LoadMap에서 보장. 버퍼·원본 크기는 쓰기 전에 확인
        if (st.tiles.size() != width * height || st.tiles.size() > ctx->megatile_states_buffer.size())
        {
            SetError("SCSim_GetMegatileStates: unexpected tile buffer size " + std::to_string(st.tiles.size()));
            return false;
        }

        SCSim::MegatileState* out = ctx->megatile_states_buffer.data();
        for (const bwgame::tile_t& tile : st.tiles)
        {
            out->visible = tile.visible;
            out->explored = tile.explored;
            out->flags = tile.flags;
            ++out;
        }

        *out_megatile_states = ctx->megatile_states_buffer.data();
        // 경계 축소: 맵 크기 <= kMaxMapMegatiles(256)는 LoadMap에서 보장
        *out_width_megatile = static_cast<uint32_t>(width);
        *out_height_megatile = static_cast<uint32_t>(height);
        return true;
    }

}  // extern "C"



namespace //type traits, OpenBW와 일치 검증
{
    template<typename T>
    struct ContainerMaxSize;

    template<typename T, size_t N, size_t G>
    struct ContainerMaxSize<bwgame::object_container<T, N, G>>
    {
        static constexpr size_t value = N;
    };

    template<typename T>
    struct StaticVectorCapacity;

    template<typename T, size_t N>
    struct StaticVectorCapacity<bwgame::static_vector<T, N>>
    {
        static constexpr size_t value = N;
    };

    // Unit 관련 데이터 검증
    static_assert(ContainerMaxSize<decltype(bwgame::state::units_container)>::value == static_cast<size_t>(SCSim::kMaxUnits));
    // UnitIdToIndex: OpenBW unit_id_32 형식(하위 11비트 = index + 1, 상위 = 세대)
    static_assert(static_cast<uint32_t>(SCSim::kMaxUnits) <= 0x7FFu, "슬롯 인덱스 + 1이 11비트 안에 들어가야 함");
    static_assert(SCSim::UnitIdToIndex(SCSim::kInvalidUnitId) == SCSim::kInvalidUnitIndex);
    static_assert(SCSim::UnitIdToIndex(1u) == 0u);                                                     // 인덱스 0, 세대 0
    static_assert(SCSim::UnitIdToIndex(1u | (1u << 11)) == 0u);                                        // 세대 비트 무시
    static_assert(SCSim::UnitIdToIndex(static_cast<uint32_t>(SCSim::kMaxUnits)) == static_cast<uint32_t>(SCSim::kMaxUnits) - 1u);   // 마지막 슬롯
    static_assert(SCSim::UnitIdToIndex(static_cast<uint32_t>(SCSim::kMaxUnits) + 1u) == SCSim::kInvalidUnitIndex);                 // 풀 범위 밖
    static_assert(SCSim::UnitIdToIndex(1u << 11) == SCSim::kInvalidUnitIndex);                          // 인덱스 비트 0 + 세대만 있음

    static_assert(ContainerMaxSize<decltype(bwgame::state::sprites_container)>::value == static_cast<size_t>(SCSim::kMaxSprites));
    static_assert(ContainerMaxSize<decltype(bwgame::state::images_container)>::value == static_cast<size_t>(SCSim::kMaxImages));
    using SelectionArray = decltype(bwgame::action_state::selection);
    static_assert(std::tuple_size_v<SelectionArray> == static_cast<size_t>(SCSim::kMaxActionPlayers));
    static_assert(StaticVectorCapacity<SelectionArray::value_type>::value == static_cast<size_t>(SCSim::kMaxSelection));
    static_assert(std::tuple_size_v<decltype(bwgame::state::players)> == static_cast<size_t>(SCSim::Player::kCount));
    static_assert(std::is_same_v<decltype(bwgame::state::current_minerals)::value_type, int32_t>);
    static_assert(std::is_same_v<decltype(bwgame::state::current_gas)::value_type, int32_t>);
    static_assert(std::is_same_v<std::underlying_type_t<bwgame::ImageTypes>, decltype(SCSim::ImageData::image_type)>);

    // SpriteType
    static_assert(static_cast<int32_t>(bwgame::SpriteTypes::None) == SCSim::kMaxSpriteTypes);
    static_assert(std::is_same_v<std::underlying_type_t<bwgame::SpriteTypes>, decltype(SCSim::SpriteData::sprite_type)>);

    // Fp8
    static_assert(std::is_same_v<decltype(bwgame::unit_t::hp), bwgame::fp8>);
    static_assert(std::is_same_v<decltype(bwgame::unit_t::shield_points), bwgame::fp8>);
    static_assert(std::is_same_v<decltype(bwgame::unit_t::energy), bwgame::fp8>);
    static_assert(bwgame::fp8::fractional_bits == 8 && sizeof(bwgame::fp8::raw_type) == sizeof(int32_t));

    // SelectionCircle
    static_assert(static_cast<int32_t>(bwgame::ImageTypes::IMAGEID_Selection_Circle_22pixels) == SCSim::kImageTypeSelectionCircleBase);
    static_assert(static_cast<int32_t>(bwgame::ImageTypes::IMAGEID_Selection_Circle_224pixels)
        == SCSim::kImageTypeSelectionCircleBase + SCSim::kSelectionCircleSizeCount - 1);

    // Player Data
    // Alliances: 12 × 12, int — PlayerData::alliances 행과 크기·타입 일치
    static_assert(std::tuple_size_v<decltype(bwgame::state::alliances)> == static_cast<size_t>(SCSim::Player::kCount));
    static_assert(std::tuple_size_v<decltype(bwgame::state::alliances)::value_type> == std::extent_v<decltype(SCSim::PlayerData::alliances)>);
    static_assert(std::is_same_v<decltype(bwgame::state::alliances)::value_type::value_type, int32_t>);

    // ---- 플래그 타입 검증 ----
    // 1) 공개 enum과 OpenBW enum의 기반 타입이 같은지
    static_assert(std::is_same_v<
        std::underlying_type_t<decltype(SCSim::SpriteFlags::None)>,
        std::underlying_type_t<bwgame::sprite_t::flags_t>>);
    static_assert(std::is_same_v<
        std::underlying_type_t<decltype(SCSim::ImageFlags::None)>,
        std::underlying_type_t<bwgame::image_t::flags_t>>);
    static_assert(std::is_same_v<
        std::underlying_type_t<decltype(SCSim::UnitStatusFlags::None)>,
        std::underlying_type_t<bwgame::unit_t::status_flags_t>>);

    // 2) 실제 복사 대상인 flags 필드가 int이고, 경계 타입(uint32_t)과 폭이 같은지 (비트 재해석만 일어남)
    static_assert(std::is_same_v<decltype(bwgame::sprite_t::flags), int>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::flags), int>);
    static_assert(std::is_same_v<decltype(bwgame::unit_t::status_flags), int>);
    static_assert(sizeof(int) == sizeof(uint32_t));

    // 3) 경계 구조체 필드 타입이 공개 enum 기반 타입과 같은지
    static_assert(std::is_same_v<decltype(SCSim::SpriteData::flags),
        std::underlying_type_t<decltype(SCSim::SpriteFlags::None)>>);
    static_assert(std::is_same_v<decltype(SCSim::ImageData::flags),
        std::underlying_type_t<decltype(SCSim::ImageFlags::None)>>);
    // 4) size_t 인덱스 → uint32_t 축소의 안전 근거 (Fill 함수 주석 참고)
    //    인덱스는 컨테이너 상한으로 컴파일타임에 보장, frame_index는 FillImageData의 assert로 확인
    static_assert(std::is_same_v<decltype(bwgame::sprite_t::index), size_t>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::index), size_t>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::frame_index), size_t>);
    static_assert(ContainerMaxSize<decltype(bwgame::state::sprites_container)>::value <= std::numeric_limits<uint32_t>::max());
    static_assert(ContainerMaxSize<decltype(bwgame::state::images_container)>::value <= std::numeric_limits<uint32_t>::max());

    // 5) OpenBW int 원본 타입 = 경계 필드 타입 (변환 없이 대입되는지)
    static_assert(std::is_same_v<decltype(bwgame::sprite_t::owner), decltype(SCSim::SpriteData::owner)>);
    static_assert(std::is_same_v<decltype(bwgame::sprite_t::elevation_level), decltype(SCSim::SpriteData::elevation_level)>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::modifier), decltype(SCSim::ImageData::modifier)>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::modifier_data1), decltype(SCSim::ImageData::modifier_data1)>);
    static_assert(std::is_same_v<decltype(bwgame::image_t::frozen_y_value), decltype(SCSim::ImageData::frozen_y_value)>);
    static_assert(std::is_same_v<decltype(bwgame::xy::x), int32_t>);
    static_assert(std::is_same_v<std::underlying_type_t<bwgame::UnitTypes>, std::underlying_type_t<SCSim::UnitType>>);
    static_assert(std::is_same_v<decltype(bwgame::unit_id_32::raw_value), decltype(SCSim::UnitData::id)>);
    static_assert(std::is_same_v<decltype(bwgame::player_t::color), decltype(SCSim::PlayerData::color)>);
    static_assert(static_cast<uint32_t>(SCSim::kMaxSprites) - 1 < SCSim::kInvalidSpriteIndex);
    static_assert(SCSim::SpriteFlags::Turret == bwgame::sprite_t::flag_turret);
    static_assert(SCSim::SpriteFlags::Hidden == bwgame::sprite_t::flag_hidden);
    static_assert(SCSim::SpriteFlags::Burrowed == bwgame::sprite_t::flag_burrowed);
    static_assert(SCSim::SpriteFlags::IscriptNoBrk == bwgame::sprite_t::flag_iscript_nobrk);

    static_assert(SCSim::ImageFlags::HorizontallyFlipped == bwgame::image_t::flag_horizontally_flipped);
    static_assert(SCSim::ImageFlags::YFrozen == bwgame::image_t::flag_y_frozen);
    static_assert(SCSim::ImageFlags::HasDirectionalFrames == bwgame::image_t::flag_has_directional_frames);
    static_assert(SCSim::ImageFlags::HasIscriptAnimations == bwgame::image_t::flag_has_iscript_animations);
    static_assert(SCSim::ImageFlags::Clickable == bwgame::image_t::flag_clickable);
    static_assert(SCSim::ImageFlags::Hidden == bwgame::image_t::flag_hidden);
    static_assert(SCSim::ImageFlags::UsesSpecialOffset == bwgame::image_t::flag_uses_special_offset);

    // unit_t::status_flags 원본 비트 일치 검증
    static_assert(SCSim::UnitStatusFlags::Completed == bwgame::unit_t::status_flag_completed);
    static_assert(SCSim::UnitStatusFlags::GroundedBuilding == bwgame::unit_t::status_flag_grounded_building);
    static_assert(SCSim::UnitStatusFlags::Flying == bwgame::unit_t::status_flag_flying);
    static_assert(SCSim::UnitStatusFlags::Burrowed == bwgame::unit_t::status_flag_burrowed);
    static_assert(SCSim::UnitStatusFlags::InBunker == bwgame::unit_t::status_flag_in_bunker);
    static_assert(SCSim::UnitStatusFlags::Loaded == bwgame::unit_t::status_flag_loaded);
    static_assert(SCSim::UnitStatusFlags::RequiresDetector == bwgame::unit_t::status_flag_requires_detector);
    static_assert(SCSim::UnitStatusFlags::Cloaked == bwgame::unit_t::status_flag_cloaked);
    static_assert(SCSim::UnitStatusFlags::Disabled == bwgame::unit_t::status_flag_disabled);
    static_assert(SCSim::UnitStatusFlags::PassivelyCloaked == bwgame::unit_t::status_flag_passively_cloaked);
    static_assert(SCSim::UnitStatusFlags::OrderNotInterruptible == bwgame::unit_t::status_flag_order_not_interruptible);
    static_assert(SCSim::UnitStatusFlags::IscriptNoBrk == bwgame::unit_t::status_flag_iscript_nobrk);
    static_assert(SCSim::UnitStatusFlags::CannotAttack == bwgame::unit_t::status_flag_cannot_attack);
    static_assert(SCSim::UnitStatusFlags::CanTurn == bwgame::unit_t::status_flag_can_turn);
    static_assert(SCSim::UnitStatusFlags::CanMove == bwgame::unit_t::status_flag_can_move);
    static_assert(SCSim::UnitStatusFlags::Collision == bwgame::unit_t::status_flag_collision);
    static_assert(SCSim::UnitStatusFlags::Immovable == bwgame::unit_t::status_flag_immovable);
    static_assert(SCSim::UnitStatusFlags::GroundUnit == bwgame::unit_t::status_flag_ground_unit);
    static_assert(SCSim::UnitStatusFlags::NoCollide == bwgame::unit_t::status_flag_no_collide);
    static_assert(SCSim::UnitStatusFlags::Gathering == bwgame::unit_t::status_flag_gathering);
    static_assert(SCSim::UnitStatusFlags::TurretWalking == bwgame::unit_t::status_flag_turret_walking);
    static_assert(SCSim::UnitStatusFlags::Invincible == bwgame::unit_t::status_flag_invincible);
    static_assert(SCSim::UnitStatusFlags::ReadyToAttack == bwgame::unit_t::status_flag_ready_to_attack);
    static_assert(SCSim::UnitStatusFlags::SpeedUpgrade == bwgame::unit_t::status_flag_speed_upgrade);
    static_assert(SCSim::UnitStatusFlags::CooldownUpgrade == bwgame::unit_t::status_flag_cooldown_upgrade);
    static_assert(SCSim::UnitStatusFlags::Hallucination == bwgame::unit_t::status_flag_hallucination);
    static_assert(SCSim::UnitStatusFlags::LifetimeExpired == bwgame::unit_t::status_flag_lifetime_expired);

    static_assert(std::is_same_v<decltype(SCSim::UnitData::sprite_flags),
        std::underlying_type_t<decltype(SCSim::SpriteFlags::None)>>);

    // tile_t ↔ MegatileState 1:1 검증
    static_assert(sizeof(bwgame::tile_t) == sizeof(SCSim::MegatileState));
    static_assert(std::is_same_v<decltype(bwgame::tile_t::visible), decltype(SCSim::MegatileState::visible)>);
    static_assert(std::is_same_v<decltype(bwgame::tile_t::explored), decltype(SCSim::MegatileState::explored)>);
    static_assert(std::is_same_v<decltype(bwgame::tile_t::flags), decltype(SCSim::MegatileState::flags)>);
    static_assert(offsetof(bwgame::tile_t, visible) == offsetof(SCSim::MegatileState, visible));
    static_assert(offsetof(bwgame::tile_t, explored) == offsetof(SCSim::MegatileState, explored));
    static_assert(offsetof(bwgame::tile_t, flags) == offsetof(SCSim::MegatileState, flags));
    static_assert(SCSim::MegatileFlags::HasCreep == bwgame::tile_t::flag_has_creep);
}