# SPDX-License-Identifier: MIT
# Explicit opt-in keeps the private runtime separate from standard products.
option(DUST3D_BUILD_EXPERIMENTAL_ANIMATION_TESTS "Build private animation runtime contracts" OFF)
if(BUILD_TESTING AND DUST3D_BUILD_EXPERIMENTAL_ANIMATION_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_library(dust3d_experimental_animation STATIC
        "${PROJECT_SOURCE_DIR}/dust3d/animation/animation_generator.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/sound_event_detector.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/ExperimentalAnimatedGlb.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/ExperimentalFishIdle.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/ExperimentalFishIdleFbx.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/FishIdleEvaluation.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/GroundedFishIdleSound.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/GroundedFishIdleFbx.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/GroundedFishIdlePreview.cc"
        "${PROJECT_SOURCE_DIR}/native/Engine/OwnedEvaluatedSkeletonClip.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/action.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/block.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/bow.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/bow_aim.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/bow_draw.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/bow_shot.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/cast.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/cast_recover.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/cast_release.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/cast_start.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/channel.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/channel_enter.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/channel_exit.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/channel_interrupt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/cheer.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/chop.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/clap.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/clip_catalog.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/combat_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/combat_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/crouch_enter.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/crouch_exit.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/crouch_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/dance.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/dodge.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/dodge_roll.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/drink.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/eat.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/emote_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/fall.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/floor_transition.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/gait.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/gait_variant.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/gather.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/get_up.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/hop.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/interact.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/interaction_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/jump.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/jump_start.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/kick.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/knockdown.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/land.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/mine.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/mounted_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/mounted_ride.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/one_hand_slash.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/parry.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/pick_up.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/point.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/pose_sequence.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/roar.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/run.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/secondary_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sit_down.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sit_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/slam.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/slash.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sleep_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sleep_lie_down.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sneak.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/spell_transition.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/sprint.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/stab.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/stance_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/stand_up.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/strafe_left.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/strafe_right.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/stunned.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_backward.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_forward.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_left.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_motion.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/swim_right.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/talk.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/throw.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/turn_left.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/turn_right.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/two_hand_swing.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/wake_up.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/walk.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/walk_backward.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/biped/wave.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/attack.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/eat.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/fly.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/glide.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/run.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/strike.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/bird/walk.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/fish/attack.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/fish/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/fish/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/fish/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/fish/swim.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/attack.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/bite.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/fly.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/rub_hands.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/insect/walk.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/attack.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/eat.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/roar.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/run.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/quadruped/walk.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/snake/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/snake/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/snake/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/snake/slither.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/snake/strike.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/attack.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/die.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/hurt.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/idle.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/run.cc"
        "${PROJECT_SOURCE_DIR}/dust3d/animation/spider/walk.cc"
    )
    target_include_directories(dust3d_experimental_animation PUBLIC
        "${PROJECT_SOURCE_DIR}/native/Engine")
    target_link_libraries(dust3d_experimental_animation PUBLIC dust3d_engine dust3d_core)
    set(fixture "${CMAKE_CURRENT_BINARY_DIR}/fish_idle_pcm_fixture.h")
    add_custom_command(OUTPUT "${fixture}"
        COMMAND "${Python3_EXECUTABLE}" -B
            "${PROJECT_SOURCE_DIR}/tests/core/write_fish_idle_pcm_fixture.py" "${fixture}"
        DEPENDS
            "${PROJECT_SOURCE_DIR}/tests/core/generate_fish_idle_pcm_fixture.py"
            "${PROJECT_SOURCE_DIR}/tests/core/write_fish_idle_pcm_fixture.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/examples/goldfish.json"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/__init__.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/__main__.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/decompile.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/ds3.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/export.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/gamekit.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/garment.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/glb.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/metrics.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/quality.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/render.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/seams.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/shapes.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/spec.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/tune.py"
            "${PROJECT_SOURCE_DIR}/tools/agent_modeling/dust3d_agent/wire.py"
            "${PROJECT_SOURCE_DIR}/application/resources/rig_fish.xml"
        VERBATIM)
    add_executable(dust3d_experimental_animation_tests
        "${PROJECT_SOURCE_DIR}/tests/core/experimental_animation_runtime_tests.cc"
        "${PROJECT_SOURCE_DIR}/tests/core/fish_idle_pcm_owner_source_contract.cc"
        "${PROJECT_SOURCE_DIR}/tests/core/selected_animated_glb_owner_source_contract.cc"
        "${PROJECT_SOURCE_DIR}/tests/core/selected_fish_idle_fbx_owner_source_contract.cc"
        "${fixture}")
    target_include_directories(dust3d_experimental_animation_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_SOURCE_DIR}/third_party")
    target_link_libraries(dust3d_experimental_animation_tests PRIVATE dust3d_experimental_animation)
    if(MSVC)
        target_compile_options(dust3d_experimental_animation_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(dust3d_experimental_animation_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME experimental_animation_runtime_contracts COMMAND dust3d_experimental_animation_tests)
    set_tests_properties(experimental_animation_runtime_contracts PROPERTIES TIMEOUT 60)
    add_executable(dust3d_source_rigged_export_tests
        "${PROJECT_SOURCE_DIR}/tests/core/source_rigged_export_tests.cc" "${fixture}")
    target_include_directories(dust3d_source_rigged_export_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_SOURCE_DIR}/third_party")
    target_link_libraries(dust3d_source_rigged_export_tests PRIVATE dust3d_experimental_animation)
    add_test(NAME source_rigged_export_contracts
        COMMAND dust3d_source_rigged_export_tests "${PROJECT_SOURCE_DIR}/tests/core/fixtures")
    set_tests_properties(source_rigged_export_contracts PROPERTIES TIMEOUT 60)
    add_executable(dust3d_directional_walk_parameter_tests
        "${PROJECT_SOURCE_DIR}/tests/core/directional_walk_parameter_tests.cc")
    target_link_libraries(dust3d_directional_walk_parameter_tests PRIVATE dust3d_experimental_animation)
    add_test(NAME directional_walk_parameter_contracts COMMAND dust3d_directional_walk_parameter_tests)
    set_tests_properties(directional_walk_parameter_contracts PROPERTIES TIMEOUT 60)
    add_executable(dust3d_reference_animation_timing_tests
        "${PROJECT_SOURCE_DIR}/tests/core/reference_animation_timing_tests.cc")
    target_include_directories(dust3d_reference_animation_timing_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(dust3d_reference_animation_timing_tests PRIVATE dust3d_experimental_animation dust3d_fbx_reference)
    foreach(mode IN ITEMS pose fbx pcm)
        add_test(NAME reference_animation_${mode}_timing_contracts
            COMMAND dust3d_reference_animation_timing_tests ${mode} "${CMAKE_CURRENT_BINARY_DIR}")
        set_tests_properties(reference_animation_${mode}_timing_contracts PROPERTIES TIMEOUT 60)
    endforeach()
endif()
