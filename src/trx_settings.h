#pragma once

#include <stddef.h>

// What TRX starts with: the settings files its engines for Tomb Raider I, II
// and III write on a first run, as of 1.13 (1.12 has the same). Left out
// is what no level hands on: the window, the screen, the controls, the language.
// The same as in trx-suite's src/engine/trxsettings.ts.

#define ALL_ENGINES \
    "\"airbar_color\":\"blue\",\"airbar_color_ps1\":\"teal-green\"," \
    "\"airbar_location\":\"top_right\",\"ally_hostility_policy\":\"shared\"," \
    "\"ambient_volume\":1,\"ammo_counter_location\":\"top_right\"," \
    "\"anisotropy_filter\":16,\"background_blur\":0,\"background_brightness\":1," \
    "\"bar_scale\":1,\"blood_effects\":\"red\",\"borders\":0,\"braid_status\":\"on\"," \
    "\"camera_speed\":5,\"change_pierre_spawn\":true,\"cheat_keys\":true," \
    "\"controls_model\":\"auto\",\"creature_drown_policy\":\"accurate\"," \
    "\"cutscene_volume\":1,\"disable_extra_guns\":false," \
    "\"disable_healing_between_levels\":false,\"disable_medpacks\":false," \
    "\"disable_trex_collision\":false,\"dither_mode\":\"disabled\"," \
    "\"enable_3d_pickups\":true,\"enable_affine_mapping\":false," \
    "\"enable_all_upv_wakes\":false,\"enable_ally_kill_count\":true," \
    "\"enable_ally_targeting\":true,\"enable_alternative_turns\":true," \
    "\"enable_ambient_crossfade\":true,\"enable_auto_item_selection\":true," \
    "\"enable_bar_flashing\":true,\"enable_bar_side_borders\":false," \
    "\"enable_binoculars\":false,\"enable_body_bags\":false," \
    "\"enable_buffering_func_keys\":false,\"enable_buffering_inventory\":true," \
    "\"enable_cheats\":false,\"enable_cinematic_skips\":true,\"enable_cinematics\":true," \
    "\"enable_compass_stats\":true,\"enable_console\":true," \
    "\"enable_continuous_pushblocks\":false,\"enable_controlled_drops\":true," \
    "\"enable_corner_shimmying\":false,\"enable_crawl_jump\":true," \
    "\"enable_crawl_tilt\":true,\"enable_crawling\":true,\"enable_credits\":true," \
    "\"enable_crouch_roll\":true,\"enable_cutscenes\":true,\"enable_debug_anim\":false," \
    "\"enable_debug_bounding_boxes\":false,\"enable_debug_camera\":false," \
    "\"enable_debug_portals\":false,\"enable_debug_pos\":false," \
    "\"enable_debug_room_clip\":false,\"enable_debug_spheres\":false," \
    "\"enable_debug_status\":false,\"enable_debug_triggers\":false," \
    "\"enable_debug_zones\":false,\"enable_demo\":true," \
    "\"enable_endless_flare_time\":false,\"enable_endless_sprint\":false," \
    "\"enable_enemy_rotation\":true,\"enable_enhanced_saves\":true," \
    "\"enable_environment_kill_count\":true,\"enable_exit_fade_effects\":true," \
    "\"enable_fade_effects\":true,\"enable_fast_pickups\":false," \
    "\"enable_fast_pull_up\":false,\"enable_fast_shimmying\":false," \
    "\"enable_fire_lighting\":true,\"enable_fmv\":true,\"enable_fog_bulbs\":false," \
    "\"enable_footprints\":true,\"enable_game_ui\":true,\"enable_glide_cameras\":true," \
    "\"enable_gun_glow\":true,\"enable_gun_lighting\":true," \
    "\"enable_hall_of_mirrors\":false,\"enable_idle_pose_camera\":false," \
    "\"enable_inverted_look\":false,\"enable_invulnerability\":false," \
    "\"enable_item_examining\":true,\"enable_jump_twists\":true," \
    "\"enable_killer_pushblocks\":true,\"enable_lara_mic\":false," \
    "\"enable_lean_jumping\":true,\"enable_ledge_jumps\":true,\"enable_legal\":true," \
    "\"enable_lighting\":true,\"enable_manual_camera\":false," \
    "\"enable_monkey_bar_edge_deflect\":true,\"enable_monkey_bar_shimmy_turn\":true," \
    "\"enable_multiple_pickups\":true,\"enable_music_in_inventory\":true," \
    "\"enable_music_in_menu\":true,\"enable_music_on_death\":false," \
    "\"enable_palette_quantize\":false,\"enable_photo_mode_collision\":true," \
    "\"enable_photo_mode_ui\":true,\"enable_pickup_aids\":true," \
    "\"enable_pitched_sounds\":true,\"enable_play_previous_levels\":true," \
    "\"enable_poison_vision\":true,\"enable_ps1_blending\":false," \
    "\"enable_ps1_crystals\":true,\"enable_ps1_fog\":false," \
    "\"enable_ps1_pixel_aspect\":false,\"enable_ps1_rain\":false,\"enable_ps1_sfx\":true," \
    "\"enable_rain_splashes\":true,\"enable_reflections\":true," \
    "\"enable_responsive_crawl\":true,\"enable_responsive_passport\":true," \
    "\"enable_responsive_sprint\":true,\"enable_review_markers\":false," \
    "\"enable_shotgun_flash\":true,\"enable_skybox\":true,\"enable_slide_to_run\":true," \
    "\"enable_smooth_bars\":false,\"enable_smooth_wall_deflect\":true," \
    "\"enable_soft_statics\":false,\"enable_spherical_fog\":true,\"enable_sprint\":true," \
    "\"enable_static_lighting\":true,\"enable_swamp_sidestepping\":true," \
    "\"enable_swing_cancel\":true,\"enable_textures\":true,\"enable_toggle_crouch\":false," \
    "\"enable_toggle_sprint\":false,\"enable_total_stats\":true," \
    "\"enable_tr2_jumping\":true,\"enable_tr2_swim_cancel\":true," \
    "\"enable_tr2_swimming\":true,\"enable_tr3_sidesteps\":true," \
    "\"enable_trapezoid_filter\":true,\"enable_underwater_anim_sfx\":true," \
    "\"enable_underwater_auto_draw\":true,\"enable_uw_roll\":true,\"enable_wading\":true," \
    "\"enable_walk_to_items\":false,\"enable_weather\":true,\"enable_wireframe\":false," \
    "\"enable_wraparound\":true,\"enemy_health_scale\":1," \
    "\"enemy_healthbar_color\":\"grey\",\"enemy_healthbar_color_allies\":\"teal\"," \
    "\"enemy_healthbar_color_allies_ps1\":\"yellow-green\"," \
    "\"enemy_healthbar_color_ps1\":\"orange-red\"," \
    "\"enemy_healthbar_location\":\"bottom_left\",\"enemy_healthbar_show_mode\":\"always\"," \
    "\"exposurebar_color\":\"cyan\",\"exposurebar_color_ps1\":\"dark-blue-red\"," \
    "\"exposurebar_location\":\"top_right\",\"fix_alligator_ai\":true," \
    "\"fix_animated_spikes\":true,\"fix_animated_sprites\":true,\"fix_bear_ai\":true," \
    "\"fix_bird_start_pos\":true,\"fix_breakable_wall_clip\":true," \
    "\"fix_bridge_collision\":true,\"fix_chainblock_secret_sound\":true," \
    "\"fix_descending_glitch\":true,\"fix_enemy_route_delay\":true," \
    "\"fix_falling_glitch\":true,\"fix_flare_throw_priority\":true," \
    "\"fix_floor_data_issues\":true,\"fix_free_flare_glitch\":true," \
    "\"fix_item_duplication_glitch\":true,\"fix_item_rots\":true," \
    "\"fix_lara_pickup_embed\":true,\"fix_lift_collision\":true,\"fix_m16_accuracy\":true," \
    "\"fix_monkey_pickup_priority\":true,\"fix_pipeman_aim\":true," \
    "\"fix_projectile_brightness\":true,\"fix_qwop_glitch\":true," \
    "\"fix_secrets_killing_music\":true,\"fix_sliding_sfx\":true," \
    "\"fix_smoke_emitters\":true,\"fix_step_glitch\":true,\"fix_texture_issues\":true," \
    "\"fix_underwater_crawl\":true,\"fix_wade_sprint\":true,\"fix_wade_wall_hit\":true," \
    "\"fix_walk_run_jump\":true,\"fix_wall_geometry\":true,\"fmv_filter\":\"bilinear\"," \
    "\"fmv_volume\":1,\"fog_color\":\"#000000\",\"fog_end\":30,\"fog_start\":22," \
    "\"fog_transparency\":false,\"fov\":80,\"fps\":60,\"game_brightness\":1," \
    "\"game_modes_policy\":\"never\",\"gamma\":2.5,\"golden_lara\":false," \
    "\"harpoon_recoil\":4,\"healthbar_color\":\"red\"," \
    "\"healthbar_color_ps1\":\"red-green\",\"healthbar_location\":\"top_left\"," \
    "\"healthbar_poison_color\":\"yellow\",\"healthbar_poison_color_ps1\":\"yellow\"," \
    "\"idle_pose_timeout\":60,\"instant_save_load_screen\":false," \
    "\"intro_fmv_mode\":\"new-game\",\"inventory_ambient_volume\":1," \
    "\"inventory_fade_effects\":true,\"inventory_music_volume\":1,\"lara_damage_scale\":1," \
    "\"level_start_transition\":\"cross-fade\",\"load_music_triggers\":true," \
    "\"load_save_disabled\":false,\"loading_screens\":\"disabled\"," \
    "\"lockout_option_ring\":false,\"look_mode\":\"enhanced\"," \
    "\"m16_aim_mode\":\"original\",\"master_volume\":0.8,\"maximum_quick_save_slots\":1," \
    "\"menu_style\":\"ps1\",\"menu_system\":\"ring\",\"multisampling_factor\":1," \
    "\"music_load_condition\":\"non-ambient\",\"music_volume\":1," \
    "\"mute_out_of_focus\":true,\"new_game_plus_unlock\":false," \
    "\"pause_fade_effects\":true,\"pause_on_focus_lost\":false,\"pickup_scale\":1," \
    "\"play_any_level\":false,\"quick_guns_mode\":\"draw-and-holster\"," \
    "\"remember_gun_status\":true,\"restore_ps1_enemies\":false," \
    "\"ring_memory_mode\":\"off\",\"screenshot_format\":\"jpg\",\"show_ammo\":true," \
    "\"show_bars\":true,\"show_crystals\":false,\"show_deaths\":true," \
    "\"show_distance_travelled\":true,\"show_kills\":true,\"show_level_header\":false," \
    "\"show_loading_bar\":false,\"show_medipacks_used\":true,\"show_pickups\":true," \
    "\"show_pickups_overlay\":true,\"show_secrets\":true,\"show_time_taken\":true," \
    "\"show_title_version\":true,\"show_totals\":true,\"sound_volume\":1," \
    "\"sprintbar_color\":\"green\",\"sprintbar_color_ps1\":\"red-yellow\"," \
    "\"sprintbar_location\":\"top_right\",\"sprite_lock_mode\":\"perspective\"," \
    "\"start_lara_hitpoints\":1000,\"stats_fade_effects\":true," \
    "\"stats_transition_style\":\"immediate\",\"style\":\"bordered\"," \
    "\"sunglasses_mode\":\"off\",\"sunglasses_reflective\":true," \
    "\"supersampling_factor\":1,\"target_change_mode\":\"off\"," \
    "\"target_mode\":\"full-lock\",\"text_scale\":1,\"texture_filter\":\"point\"," \
    "\"turbo_speed\":0,\"ui_brightness\":1,\"ui_filter\":\"point\"," \
    "\"underwater_ambient_volume\":1,\"underwater_muffle\":\"off\"," \
    "\"underwater_music_volume\":1,\"upscaling_factor\":1,\"upscaling_filter\":\"point\"," \
    "\"vertex_snap_mode\":\"disabled\",\"wall_glitch_mode\":\"fixed\"," \
    "\"water_color_mode\":\"custom\",\"water_tint_mode\":\"responsive\"," \
    "\"wireframe_width\":2.5,"

// By the number of the engine, as in the file's name, TR<n>X.json5.
static const char *const TRX_SETTINGS[] = {
    NULL,
    "{" ALL_ENGINES
    "\"bar_look\":\"tr1_pc\",\"breeze_mode\":\"tr2\",\"camera_mode\":\"tr1\","
    "\"demo_delay\":16,\"enable_back_slope_stumble\":false,\"enable_boulder_shake\":false,"
    "\"enable_bouncy_grenades\":false,\"enable_droplets\":false,"
    "\"enable_slow_ledge_swing\":false,\"enable_snap_interactions\":true,"
    "\"enable_step_roll_boost\":true,\"enable_timer_in_inventory\":false,"
    "\"fix_speeches_killing_music\":true,\"fix_water_exit\":false,"
    "\"inventory_background_style\":\"transparent\",\"jump_lock_mode\":\"tuned\","
    "\"lighting_contrast\":\"medium\",\"maximum_save_slots\":25,"
    "\"pause_background_style\":\"transparent-dark\",\"progressbar_color\":\"maroon\","
    "\"progressbar_color_ps1\":\"maroon\",\"projectile_area_damage\":\"single-sweep\","
    "\"save_crystal_mode\":\"off\",\"shadow_type\":\"circle\","
    "\"stats_background_style\":\"transparent\",\"water_color\":\"#72FFFF\"}",
    "{" ALL_ENGINES
    "\"bar_look\":\"tr2_ps1\",\"breeze_mode\":\"tr2\",\"camera_mode\":\"tr2\","
    "\"demo_delay\":30,\"enable_back_slope_stumble\":false,\"enable_boulder_shake\":true,"
    "\"enable_bouncy_grenades\":false,\"enable_droplets\":false,"
    "\"enable_slow_ledge_swing\":false,\"enable_snap_interactions\":true,"
    "\"enable_step_roll_boost\":false,\"enable_timer_in_inventory\":true,"
    "\"fix_speeches_killing_music\":false,\"fix_water_exit\":true,"
    "\"inventory_background_style\":\"pattern-wave\",\"jump_lock_mode\":\"legacy\","
    "\"lighting_contrast\":\"medium\",\"maximum_save_slots\":24,"
    "\"pause_background_style\":\"transparent-dark\",\"progressbar_color\":\"purple\","
    "\"progressbar_color_ps1\":\"purple-teal\",\"projectile_area_damage\":\"single-sweep\","
    "\"save_crystal_mode\":\"off\",\"shadow_type\":\"circle\","
    "\"stats_background_style\":\"pattern-wave\",\"water_color\":\"#80E0FF\"}",
    "{" ALL_ENGINES
    "\"bar_look\":\"tr3_ps1\",\"breeze_mode\":\"tr3\",\"camera_mode\":\"tr3\","
    "\"demo_delay\":30,\"enable_back_slope_stumble\":true,\"enable_boulder_shake\":true,"
    "\"enable_bouncy_grenades\":true,\"enable_droplets\":true,"
    "\"enable_slow_ledge_swing\":true,\"enable_snap_interactions\":false,"
    "\"enable_step_roll_boost\":false,\"enable_timer_in_inventory\":true,"
    "\"fix_speeches_killing_music\":false,\"fix_water_exit\":false,"
    "\"inventory_background_style\":\"monochrome\",\"jump_lock_mode\":\"legacy\","
    "\"lighting_curve\":\"saturate\",\"maximum_save_slots\":24,"
    "\"pause_background_style\":\"monochrome\",\"progressbar_color\":\"purple\","
    "\"progressbar_color_ps1\":\"purple-teal\",\"projectile_area_damage\":\"multi-sweep\","
    "\"save_crystal_mode\":\"heal\",\"shadow_type\":\"sprite\","
    "\"stats_background_style\":\"monochrome\",\"water_color\":\"#80E0FF\"}",
};

#undef ALL_ENGINES
