# The computer players (docs/BOTS.md): virtual clients that read the world through a read-only view and send ants::sim::Commands through the door a person
# uses. They depend on the simulation only: no SDL, no sockets, no threads, no clock, so the library builds for the web too.
add_library(ants_ai STATIC
    bot.cpp
    # CommanderBot (docs/COMMANDER_BOT.md): one single-purpose module per job (Issue #701).
    commander_bot.cpp
    commander_steps.cpp
    commander_steps_open.cpp
    commander_steps_bridged.cpp
    commander_threats.cpp
    commander_economy.cpp
    commander_dispatch.cpp
    commander_strategy.cpp
    commander_reflex.cpp
    commander_squad.cpp
    commander_drown.cpp
    commander_support.cpp
    commander_roles.cpp
    commander_vault.cpp
    commander_routes.cpp
    commander_playbooks.cpp
    commander_team.cpp
    commander_bomber.cpp
    commander_bomb_sites.cpp
    commander_base_bomb.cpp
    commander_torch.cpp
    commander_thief_guard.cpp
    commander_policy.cpp
    commander_combat_food.cpp
    commander_midfield.cpp
    commander_ring.cpp
    commander_survival.cpp
    bot_trace.cpp
    bot_view.cpp
    fog_memory.cpp
    explore_task.cpp
    map_info.cpp
    island_info.cpp
    reach_guard.cpp
    refusal_memory.cpp
    pursuit_watch.cpp
    bomb_detour.cpp
    mud_hump.cpp
    gate_info.cpp
    gate_goal.cpp
    gate_task.cpp
    field_plan.cpp
    field_task.cpp
    island_tasks.cpp
    island_expedition.cpp
    island_ferry.cpp
    island_link.cpp
    island_bridge.cpp
    island_swarm.cpp
    bot_controller.cpp
    tasks.cpp
    tactics.cpp
    standard_tasks.cpp
    standard_tasks_powerup.cpp
    standard_tasks_build.cpp
    standard_tasks_raid.cpp
    standard_tasks_harass.cpp
    standard_tasks_gate.cpp
    defence.cpp
    group_fight.cpp
    heal_task.cpp
    survival_task.cpp
    tactics_guards.cpp
    trade_evaluator.cpp
    contact_eta.cpp
    knock.cpp
    chore_worth.cpp
    opportunity_task.cpp
    thief_guard.cpp
    miner_flight_task.cpp
    plug_task.cpp
    power_stand.cpp
    fight_plan.cpp
    strip_task.cpp
    free_thief_task.cpp
    bridge_headon.cpp
    contact_task.cpp
    idle_jobs_task.cpp
    hazard_safety.cpp
    standard_bot.cpp
    brawl_task.cpp
    team_up.cpp
    worker_bot.cpp
    baselines.cpp
    arena.cpp
    arena_observer.cpp
    bot_names.cpp
)

target_include_directories(ants_ai PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>
    $<INSTALL_INTERFACE:include>
)

target_link_libraries(ants_ai PUBLIC
    ants_sim
)

set_target_properties(ants_ai PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    OUTPUT_NAME "ants_ai"
)
