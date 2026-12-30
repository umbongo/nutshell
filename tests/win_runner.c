/* tests/win_runner.c — Minimal Win32 test runner. Builds only under
 * MinGW (via `make wintest`), runs via Wine or on real Windows.
 * Covers tests that require GDI / GDI+ (icon renderer) or a real
 * pseudo-console and real child processes (the ConPTY backend). */

#ifdef _WIN32

#include <windows.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "admin_pty.h"
#include "admin_shell.h"
#include "test_framework.h"
#include "test_watchdog.h"

int _tf_failed = 0;
int _tf_run    = 0;
int _tf_skipped = 0;

/* test_icons.c */
int test_icons_all_render_non_empty(void);
int test_icons_render_at_multiple_sizes(void);
int test_icons_speaker_renders(void);
int test_icons_arrow_up_renders(void);

/* test_crypto_dpapi_win.c */
int test_dpapi_win_round_trips(void);
int test_dpapi_win_empty_is_refused(void);
int test_dpapi_win_damaged_and_truncated_blobs_fail(void);
int test_dpapi_win_small_buffer_takes_nothing(void);

/* test_md_render_win.c */
int test_md_render_win_measure_equals_paint_and_runs(void);
int test_md_render_win_loose_list_numbers(void);

/* test_chat_select_win.c */
int test_chat_select_win_runs_match_paint(void);
int test_chat_select_win_callout_line(void);
int test_chat_select_win_callout_ellipsis(void);
int test_chat_select_win_thinking_pref_modes(void);
int test_chat_select_win_thinking_compact_box(void);
int test_chat_select_win_thinking_extended_box(void);
int test_chat_select_win_thinking_drag_scrolls(void);
int test_chat_select_win_thinking_thumb_drags(void);
int test_chat_select_win_thinking_auto_follows_complete(void);
int test_chat_select_win_thinking_click_cycles_and_anchors(void);
int test_chat_select_win_thinking_mode_change_holds_reader_place(void);
int test_chat_select_win_thinking_wheel_fits_goes_to_thread(void);
int test_chat_select_win_thinking_wheel_streaming_box_takes_it(void);
int test_chat_select_win_thinking_wheel_mode_change_place(void);
int test_chat_select_win_thinking_wheel_rows_keep_own_state(void);
int test_ai_input_set_get_roundtrip_win(void);
int test_ai_input_paste_unicode_win(void);
int test_ai_input_wm_char_wide_pump_win(void);
int test_chat_select_win_mouse_and_keys(void);
int test_chat_select_shift_right_extends_one_cluster_win(void);
int test_chat_select_shift_down_extends_a_line_win(void);
int test_chat_select_shift_down_keeps_the_column_win(void);
int test_chat_select_shift_crosses_the_anchor_win(void);
int test_chat_select_shift_down_through_clipped_thinking_win(void);
int test_chat_select_highlight_lines_meet_win(void);
int test_chat_select_win_query_word(void);
int test_chat_select_win_drag_ignores_buttonless_move(void);
int test_chat_select_win_short_list(void);
int test_chat_select_win_risk_tag_words_fit(void);
int test_clv_settings_card_paint(void);
int test_clv_cmd_box_while_running(void);
int test_clv_settings_multirow_card_has_no_tick_boxes(void);
int test_chat_read_win_button_rows(void);
int test_chat_read_win_painted_equals_measured(void);
int test_chat_read_win_off_heights_unchanged(void);
int test_chat_read_win_tail_busy_hides_last(void);
int test_chat_read_win_tail_busy_off_no_relayout(void);
int test_chat_read_win_click_posts_id(void);
int test_chat_read_win_reading_draws_stop(void);
int test_chat_read_win_button_moves_to_new_row(void);
int test_chat_read_win_off_paints_as_never_on(void);
int test_chat_replay_win_command_and_tool_rows_click(void);

/* test_ai_approval_menu_win.c */
int test_ai_approval_menu_absent_win(void);
int test_ai_approval_menu_greyed_win(void);
int test_ai_approval_menu_radio_win(void);
int test_ai_approval_menu_ownerdraw_win(void);

/* test_private_file_win.c */
int test_private_file_new_log_is_private(void);
int test_private_file_existing_log_keeps_its_permissions(void);
int test_private_file_appends_and_can_be_read_while_open(void);
int test_private_file_missing_folder_reads_as_before(void);
int test_private_file_without_acls_still_logs(void);
int test_private_file_folders(void);
int test_private_file_debug_log_platform(void);
int test_session_log_locked_file_fails_and_is_due_once(void);
int test_private_file_on_a_server_that_does_not_know_the_user(void);
int test_private_file_refused_log_is_left_alone(void);
int test_private_file_folder_on_such_a_server_is_usable(void);

/* test_renderer_wide_win.c */
int test_renderer_pair_draws_one_glyph_win(void);
int test_renderer_symbol_overhangs_blank_cell_win(void);
int test_renderer_overhang_survives_run_repaint_win(void);
int test_renderer_c1_cell_draws_blank_win(void);
int test_renderer_no_linked_glyph_slice_win(void);
int test_renderer_mark_over_whole_pair_win(void);

/* test_origin_margin_win.c */
int test_origin_margin_bar_and_gap_pixels(void);
int test_origin_margin_adjacent_split(void);
int test_origin_margin_192_dpi_same_shape(void);
int test_origin_margin_no_runs_all_bg(void);

/* test_ns_slider_win.c */
int test_ns_slider_win_keys_and_notify(void);
int test_ns_slider_win_reads_as_trackbar(void);

/* test_ns_draw_level_meter_win.c */
int test_ns_draw_level_meter_win_zones_fill_and_hold(void);

/* test_ns_draw_key_win.c */
int test_ns_draw_key_win_lip_pressed_and_disabled(void);
int test_ns_draw_key_win_buffer_is_one_step(void);

/* test_ns_check_win.c */
int test_ns_check_win_check_state_round_trips(void);
int test_ns_check_win_click_toggles_and_paints(void);
int test_ns_check_win_null_and_destroy_are_safe(void);
int test_ns_check_win_switch_keys(void);

/* test_ai_panel_win.c */
int test_ai_panel_runs_a_card_into_its_own_tab(void);
int test_ai_panel_stop_types_nothing_more(void);
int test_ai_panel_tab_switch_leaves_the_queue_behind(void);
int test_ai_panel_two_queues_never_mix(void);
int test_ai_panel_lost_session_ends_the_queue(void);
int test_ai_panel_quick_reconnect_ends_the_queue(void);
int test_local_transports_are_numbered(void);
int test_ai_panel_reconnect_ends_every_approved_card(void);
int test_ai_panel_reconnect_in_the_background_ends_the_card(void);
int test_ai_panel_background_card_goes_on_in_its_own_connection(void);
int test_ai_panel_run_in_the_gap_is_not_for_the_next_connection(void);
int test_ai_panel_reconnect_while_a_reply_streams(void);
int test_ai_panel_replaced_transport_gets_nothing(void);
int test_ai_panel_reconnect_answers_a_waiting_run_command(void);
int test_ai_panel_auto_approve_asks_after_a_reconnect(void);
int test_ai_panel_follow_up_vouches_for_its_own_connection(void);
int test_ai_panel_a_click_vouches_for_the_new_connection(void);
int test_ai_panel_every_ended_session_has_its_row(void);
int test_ai_panel_refused_command_ends_the_queue(void);
int test_ai_panel_refused_run_command_goes_on(void);
int test_ai_panel_link_dies_under_a_command(void);
int test_ai_panel_run_on_a_dead_link(void);
int test_ai_panel_run_in_the_new_connection_is_not_stranded(void);
int test_ai_panel_new_chat_drops_the_queue(void);
int test_ai_panel_destroyed_with_a_queue(void);
int test_ai_panel_tab_closed_with_a_queue(void);
int test_ai_panel_tab_closed_while_a_reply_streams(void);
int test_ai_panel_late_reply_of_a_closed_tab_is_dropped(void);
int test_ai_panel_replies_land_in_their_own_tabs(void);
int test_ai_panel_background_commands_wait_in_their_tab(void);
int test_ai_panel_destroyed_while_a_reply_hangs(void);
int test_ai_panel_new_chat_while_a_reply_streams(void);
int test_ai_panel_mixed_card_waits_then_runs_in_order(void);
int test_ai_panel_unticked_row_of_a_mixed_card_does_not_run(void);
int test_ai_panel_deny_all_of_a_mixed_card_runs_nothing(void);
int test_ai_panel_auto_approved_card_runs_at_once(void);
int test_ai_panel_held_row_makes_the_card_wait(void);
int test_ai_panel_approved_row_waits_for_the_last_decision(void);
int test_ai_panel_lowered_level_leaves_an_undecided_card(void);
int test_ai_panel_mixed_card_outlives_its_connection(void);
int test_ai_panel_policy_answer_dies_with_its_tab(void);

/* test_ai_http_chat_win.c */
int test_ai_http_chat_stream_never_follows_a_redirect(void);
int test_ai_http_post_never_follows_a_redirect(void);
int test_ai_http_post_ct_never_follows_a_redirect(void);
int test_ai_http_chat_refused_redirect_policy_sends_nothing(void);
int test_ai_http_chat_stream_whole_reply_in_chunks(void);
int test_ai_http_chat_stream_cut_off_reply(void);
int test_ai_http_chat_stream_http_error_with_body(void);
int test_ai_http_chat_stream_stop_mid_reply(void);
int test_ai_http_chat_stream_slow_server(void);
int test_ai_http_chat_error_body_fills_the_buffer(void);
int test_ai_http_chat_error_body_cut_on_a_character(void);
int test_ai_http_chat_long_tools_400_gives_the_hint(void);

/* test_admin_pty_win.c */
int test_admin_pty_win_runs_a_shell(void);
int test_admin_pty_win_ctrl_c_works_when_inherited_ignored(void);
int test_admin_pty_win_close_ends_the_helper(void);
int test_admin_pty_win_refused(void);
int test_admin_pty_win_bad_shell_before_the_prompt(void);
int test_admin_pty_win_stranger_is_sent_off(void);
int test_admin_pty_win_helper_checks_the_tab(void);
int test_admin_pty_win_helper_refuses_another_exe(void);
int test_admin_pty_win_passes_the_full_path(void);
int test_admin_pty_win_keeps_every_line(void);
int test_admin_pty_win_typing_at_the_end_keeps_the_tail(void);

/* test_pw_reveal_win.c */
int test_pw_reveal_win_press_shows_release_restores_mask(void);
int test_pw_reveal_win_text_caret_selection_unchanged(void);
int test_pw_reveal_win_capture_lost_masks(void);
int test_pw_reveal_win_release_outside_masks(void);
int test_pw_reveal_win_drag_off_masks_drag_back_reveals(void);
int test_pw_reveal_win_mask_all_masks_descendants(void);
int test_pw_reveal_win_emptied_while_revealed_masks(void);
int test_pw_reveal_win_emptied_by_backspace(void);
int test_pw_reveal_win_emptied_by_clear(void);
int test_pw_reveal_win_emptied_by_replacesel(void);
int test_pw_reveal_win_emptied_by_delete_key(void);
int test_pw_reveal_win_unlisted_message_that_empties_field_masks(void);
int test_pw_reveal_win_replaced_text_masks(void);
int test_pw_reveal_win_eye_click_activates_and_no_context_menu(void);
int test_pw_reveal_win_setfont_keeps_margin(void);
int test_pw_reveal_win_empty_field_never_reveals(void);
int test_pw_reveal_win_copy_blocked_while_revealed(void);
int test_pw_reveal_win_eye_tracks_resize_and_margin(void);
int test_pw_reveal_win_destroy_while_revealed_is_clean(void);
int test_pw_prompt_win_activate_keeps_focus_on_field(void);
int test_pw_prompt_win_save_ticked_ok_returns_one(void);
int test_pw_prompt_win_save_unticked_ok_returns_zero(void);
int test_pw_prompt_win_save_ticked_cancel_returns_zero(void);
int test_own_window_ignores_other_threads(void);
int test_notice_dlg_win_opens_with_class_caption_and_controls(void);
int test_notice_dlg_win_no_action_button_when_action_empty(void);
int test_notice_dlg_win_enter_on_ok_returns_zero_and_window_is_gone(void);
int test_notice_dlg_win_escape_returns_zero(void);
int test_notice_dlg_win_close_box_returns_zero(void);
int test_notice_dlg_win_enter_on_focused_action_returns_one(void);
int test_notice_dlg_win_tab_moves_ok_action_ok(void);
int test_notice_dlg_win_tab_with_only_ok_stays_on_ok(void);
int test_notice_dlg_win_owner_enable_state_is_restored(void);
int test_notice_dlg_win_child_owner_disables_root(void);
int test_notice_dlg_win_msg_shows_table_text(void);
int test_notice_dlg_win_msg_bad_id_shows_nothing(void);
int test_notice_dlg_win_wide_label_and_long_text_stay_inside(void);
int test_notice_dlg_win_minimized_owner_centres_on_normal_position(void);
int test_notice_dlg_win_close_hides_before_inner_loop_ends(void);
int test_notice_dlg_win_single_notice_stays_visible_until_owner_enabled(void);
int test_notice_dlg_win_held_enter_does_not_dismiss(void);
int test_notice_dlg_ask_action_win(void);
int test_notice_dlg_ask_ok_win(void);
int test_notice_dlg_ask_escape_win(void);
int test_notice_dlg_ask_three_buttons_win(void);
int test_notice_dlg_ask_held_escape_win(void);
int test_notice_dlg_show_escape_still_zero_win(void);
int test_ns_font_win_bold_is_cached_and_bold(void);

/* test_telnet_io_win.c */
int test_telnet_io_win_connect_ok_and_refused(void);
int test_telnet_io_win_resolve_fails(void);
int test_telnet_io_win_negotiates_and_logs_in(void);
int test_telnet_io_win_eof_reports_closed(void);
int test_telnet_io_win_reset_under_a_command(void);
int test_telnet_io_win_serial_unique(void);
int test_telnet_io_win_queued_reports_a_stalled_peer(void);
int test_winhttp_open_refuses_while_off(void);
int test_winhttp_open_opens_while_on(void);
int test_voice_audio_start_stop(void);
int test_voice_audio_start_refused_when_gate_off(void);
int test_voice_audio_double_start_is_one_thread(void);
int test_voice_audio_restart(void);
int test_voice_audio_enumerate_defined(void);
int test_voice_audio_capture_no_device_or_data(void);
int test_voice_audio_bad_id_falls_back(void);
int test_voice_audio_error_carries_generation(void);
int test_voice_audio_queue_keeps_begin_and_end(void);
int test_voice_audio_queue_grows_past_initial_capacity(void);
int test_voice_audio_never_started(void);
int test_voice_audio_test_capture_has_no_time_limit(void);
int test_voice_audio_test_capture_keeps_no_samples(void);
int test_voice_audio_ingest_applies_gain_live(void);
int test_voice_audio_ingest_quiet_mic_not_all_zero(void);
int test_voice_audio_set_gain_coalesces(void);
int test_voice_audio_set_gain_after_begin_is_kept(void);
int test_voice_audio_live_ingest_feeds_gained_samples(void);
int test_voice_audio_conv_begin_headless(void);
int test_voice_audio_conv_turn_posted(void);
int test_voice_audio_conv_attach_live_feeds(void);
int test_voice_audio_conv_hold_wipes(void);
int test_voice_audio_conv_mode_listen_keeps_cutin_turn(void);
int test_voice_audio_conv_preempted_is_reported(void);
int test_voice_ptt_posted_keys(void);
int test_voice_ptt_posted_right_shift(void);
int test_voice_stt_refused_when_gate_off(void);
int test_voice_stt_unresolvable_target(void);
int test_voice_stt_cancel_unreachable(void);
int test_voice_stt_cancel_all_idle(void);
int test_voice_stt_retry_after_400_drops_language(void);
int test_voice_stt_retry_twice_400_delivers_the_error(void);
int test_voice_stt_no_retry_without_language_or_other_status(void);
int test_voice_stt_cancel_closes_a_blocked_request(void);
int test_voice_stt_gate_off_before_send_sends_nothing(void);
int test_voice_stt_counts_one_open_per_upload(void);
int test_voice_stt_long_transcript_delivered_whole(void);
int test_voice_net_counts(void);
int test_stt_upload_no_redirect(void);
int test_stt_upload_policy_refused(void);
int test_stt_upload_plain_still_works(void);
int test_ai_stream_ex_wav_bytes(void);
int test_ai_stream_ex_sse(void);
int test_ai_stream_ex_statuses(void);
int test_ai_stream_ex_no_redirect(void);
int test_ai_stream_ex_cancel_hang(void);
int test_ai_stream_ex_null_session(void);
int test_ai_stream_ex_policy_refused(void);
int test_ai_get_ex_reads_body(void);
int test_ai_get_ex_no_redirect(void);
int test_ai_get_ex_policy_refused(void);
int test_ai_get_ex_body_cap(void);
int test_ai_get_ex_no_session(void);
int test_ai_post_ct_max_body_cap(void);
int test_voice_net_list_kind(void);
int test_voice_lists_fetch_200(void);
int test_voice_lists_fetch_no_key(void);
int test_voice_lists_fetch_bad_key_char(void);
int test_voice_lists_fetch_401_stops(void);
int test_voice_lists_fetch_302(void);
int test_voice_lists_fetch_page_cap(void);
int test_voice_lists_fetch_gate_off(void);
int test_voice_lists_fetch_bad_shape(void);
int test_voice_lists_fetch_siliconflow_second_pass_fails(void);
int test_voice_lists_fetch_stt_two_rows(void);
int test_voice_lists_fetch_cancel(void);
int test_voice_combo_utf8_round_trip(void);
int test_voice_combo_utf8_overflow_cuts(void);
int test_ai_stream_ex_bad_recv_timeout(void);
int test_ai_stream_ex_session_kept(void);
int test_voice_lock_register_balances(void);
int test_voice_lock_owners_share_registration(void);
int test_voice_lock_is_lock_event(void);
int test_voice_voices_read_hkcu(void);
int test_voice_tts_widen_map(void);
int test_voice_tts_gate_off(void);
int test_voice_tts_start_quit_wine(void);
int test_voice_tts_speak_events_wine(void);
int test_voice_tts_sample_quits_itself(void);
int test_voice_tts_speed_sets_rate_wine(void);
int test_voice_tts_sample_replaces_the_old_one(void);
int test_voice_voices_read_long_names(void);
int test_voice_tts_exited_context_restarts(void);
int test_voice_tts_reap_by_generation(void);
int test_vconv_win_ends_ledger_zero(void);
int test_vconv_win_activate_and_enable_pause(void);
int test_vconv_win_full_turn(void);
int test_vconv_win_stale_reply_events_ignored(void);
int test_vconv_win_notice_once(void);
int test_vconv_win_off_mid_reply(void);
int test_vconv_win_events_after_their_moment_dropped(void);
int test_voice_audio_conv_end_turn(void);
int test_voice_render_null_plays_and_done(void);
int test_voice_render_flush_then_old_data(void);
int test_voice_render_gain(void);
int test_voice_render_preempt(void);
int test_voice_render_real_wine(void);
int test_voice_render_end_without_data_done(void);
int test_voice_render_speed_length_and_position(void);
int test_voice_render_speed_owner(void);
int test_voice_render_speed_underrun(void);
int test_voice_render_speed_flush_and_duck(void);
int test_voice_render_pending_keeps_order(void);
int test_voice_ais_gate_off(void);
int test_voice_ais_fake_done(void);
int test_voice_ais_empty_chunk_fails(void);
int test_voice_ais_stop_then_speak_no_old_audio(void);
int test_voice_ais_gain_survives_open(void);
int test_voice_ais_reopen_after_preempt(void);
int test_voice_ais_preempt_while_playing(void);
int test_voice_ais_done_guard_waits_for_progress(void);
int test_voice_ais_dead_worker_never_pushes(void);
int test_voice_ais_resolve_error_at_once(void);
int test_voice_ais_sample_self_quits(void);
int test_voice_ais_speed_applies_to_each_reply(void);
int test_voice_ais_done_guard_at_slow_speed(void);
int test_voice_ais_lost_chunk_done_still_ends(void);
int test_voice_ais_partial_chunk_failure_offset(void);
int test_voice_ais_same_reply_id_respeak(void);
int test_voice_ais_chunk_cap_is_an_error(void);
int test_voice_ais_quit_all_two_contexts(void);
int test_voice_ais_custom_wav_done(void);
int test_voice_ais_custom_no_key(void);
int test_voice_ais_azure_wav(void);
int test_voice_ais_eleven_pcm16(void);
int test_voice_ais_google_whole_b64(void);
int test_voice_ais_google_whole_fails(void);
int test_voice_ais_minimax_whole_hex(void);
int test_voice_ais_minimax_code_fatal(void);
int test_voice_ais_minimax_bare_header_fails(void);
int test_voice_ais_qwen_sse(void);
int test_voice_ais_qwen_error_event(void);
int test_ai_http_post_stream_ct_ex_no_session(void);
int test_ai_http_post_stream_ct_ex_refuses_content_type(void);
int test_voice_ais_mistral_sse(void);
int test_voice_ais_mistral_capture(void);
int test_voice_ais_sse_wav_then_error_event(void);
int test_voice_ais_sse_error_fixture_is_format(void);
int test_voice_ais_sse_done_only(void);
int test_voice_ais_badrate_is_format(void);
int test_voice_ais_endless_audio_capped(void);
int test_voice_ais_request_time_capped(void);
int test_voice_ais_not_wav_is_format(void);
int test_voice_ais_http_302_redirect(void);
int test_voice_ais_endless_error_body_capped(void);
int test_voice_ais_second_header_fails(void);
int test_voice_ais_empty_body_fails(void);
int test_voice_ais_http_401(void);
int test_voice_ais_http_429(void);
int test_voice_ais_http_404_and_422(void);
int test_voice_ais_oversized_line_fails(void);
int test_voice_ais_mistral_no_done_fails(void);
int test_voice_ais_partial_frame_fails(void);
int test_voice_ais_quit_while_server_hangs(void);
int test_voice_audio_conv_end_then_same_token_open(void);
int test_voice_audio_close_cannot_be_lost(void);
int test_vconv_win_send_while_hearing_batch(void);
int test_vconv_win_send_while_hearing_live_link_fails_to_fallback(void);
int test_vconv_win_ending_wipes_audio_keeps_words(void);
int test_vconv_win_fallback_failed_note(void);
int test_vconv_win_draft_cue_follows_the_box(void);
int test_vread_win_ai_press_speaks(void);
int test_vread_win_windows_waits_ready(void);
int test_vread_win_gate_refuses(void);
int test_vread_win_other_tokens_ignored(void);
int test_vread_win_error_releases_then_fresh_start(void);
int test_vread_win_start_refused_shows_error(void);
int test_vread_win_late_error_of_first_keeps_second(void);
int test_vread_win_resolve_reason(void);
int test_vread_win_empty_text_does_nothing(void);
int test_vread_win_settings_change_releases(void);
int test_vread_win_mode_switch_releases(void);
int test_vread_win_sample_stop_is_not_error(void);
int test_vread_win_chat_change_stops(void);
int test_vread_win_recording_disables_view(void);
int test_vread_win_old_context_messages_dropped(void);
int test_vread_win_no_context_gen_refuses(void);
int test_vread_win_zero_context_gen_quits(void);
int test_vread_win_stale_messages_before_new_context(void);
int test_vread_win_set_ops_releases_held_context(void);
int test_vread_win_set_ops_while_reading_other_table(void);
int test_vread_win_exited_while_reading(void);
int test_vread_win_exited_through_both_handlers(void);
int test_vread_win_exited_while_idle(void);
int test_vread_win_set_recording_stops_reading(void);
int test_vread_win_apply_unchanged_keeps_reading(void);
int test_vread_win_apply_switches_off_release(void);
int test_vread_win_engine_change_between_presses(void);
int test_vread_win_escape_then_ready_speaks_nothing(void);
int test_vread_win_second_press_before_ready_speaks_second(void);
int test_vread_win_kept_context_reused(void);
int test_vread_win_session_reg_follows_reading(void);
int test_vread_win_session_reg_refused_press_balanced(void);
int test_vread_win_chat_gone_releases_context(void);
int test_vread_win_chat_gone_while_idle_releases_context(void);
int test_vconv_win_audio_lost_leaves_ending(void);
int test_vconv_win_changed_chat_sends_and_speaks_nothing(void);
int test_vconv_win_reply_after_duck_is_full_volume(void);
int test_vconv_win_tts_error_quits_the_context(void);
int test_vconv_win_panel_dialog_pauses(void);
int test_vconv_win_speak_mode_follows_new_capture(void);
int test_vconv_win_external_send(void);
int test_vconv_win_external_send_keeps_words(void);
int test_vconv_win_external_send_unducks(void);
int test_vconv_win_new_reply_resets_times(void);
int test_vconv_win_progress_keeps_long_reply(void);
int test_vconv_win_notice_kept_if_ended_first(void);
int test_vconv_win_end_never_dropped(void);
int test_vconv_win_progress_throttled(void);
int test_vconv_win_parked_end_wins(void);
int test_vconv_win_old_echo_not_matched_while_new_reply_loads(void);
int test_vconv_win_ai_engine_started(void);
int test_vconv_win_ai_fallback_rest_of_reply(void);
int test_vconv_win_ai_and_windows_fail(void);
int test_vconv_win_ai_stale_error_ignored(void);
int test_vconv_win_no_notice_with_ai(void);
int test_vconv_win_ai_passing_retries(void);
int test_vconv_win_ai_fatal_note_once(void);
int test_vconv_win_ai_fatal_resolve(void);
int test_vconv_win_ai_fatal_format(void);
int test_vconv_win_ai_context_quit_on_voice_off(void);
int test_vconv_win_ai_fallback_keeps_duck(void);
int test_vconv_win_ai_start_failure_waits_for_speech(void);
int test_vconv_win_ai_fatal_while_not_playing(void);
int test_voice_ws_gate_off(void);
int test_voice_ws_echo(void);
int test_voice_ws_fragmented(void);
int test_voice_ws_reject(void);
int test_voice_ws_shutdown_wakes_receiver(void);
int test_voice_ws_redirect_refused(void);
int test_voice_ws_cancel_during_handshake(void);
int test_voice_ws_send_and_receive_concurrently(void);
int test_voice_live_openai_flow(void);
int test_voice_live_mistral_flow(void);
int test_voice_live_close_mid_handshake(void);
int test_voice_live_server_drops(void);
int test_voice_live_stale_token_feed(void);
int test_voice_live_openai_final_waits_for_every_commit(void);
int test_voice_live_openai_zero_commits_final_at_once(void);
int test_voice_live_connect_refused_reports_status(void);
int test_voice_live_start_refused_while_voice_off(void);
int test_voice_live_ready_timeout(void);
int test_voice_live_queue_overflow_fails_link(void);
int test_voice_live_error_event_not_fatal(void);
int test_voice_live_short_utterance_not_committed(void);
int test_voice_live_exit_wakes_ui(void);
int test_ai_http_post_ct_rejects_bad_content_type(void);
int test_thread_join_all_finish(void);
int test_thread_join_is_bounded(void);
int test_thread_join_full_list_closes_handle(void);
int test_ai_nc_fire_wakes_blocked_winhttp_call(void);

/* test_settings_label_win.c */
int test_settings_label_win_labels_fit_column(void);

/* test_ns_tip_win.c */
int test_ns_tip_win_create_styles(void);
int test_ns_tip_win_notify_static_hits_client(void);
int test_ns_tip_win_add_keeps_styles(void);
int test_ns_tip_win_count_and_text(void);
int test_ns_tip_win_rect_tool_moves(void);
int test_ns_tip_win_pop_clears_anchor(void);

/* test_ns_label_win.c */
int test_ns_label_win_disabled_is_not_etched(void);
int test_ns_label_win_leaves_other_statics(void);
/* test_ns_show_win.c */
int test_ns_show_win_paints_children_first(void);

/* test_clipboard_win.c */
int test_clipboard_win_open_waits_for_a_brief_holder(void);
int test_clipboard_win_open_gives_up_on_a_long_holder(void);

/* test_local_pty.c */
extern FILE *nspty_report;
int test_local_pty_echo_through_cmd(void);
int test_local_pty_close_with_sleeping_grandchild(void);
int test_local_pty_records_opening_bytes(void);
int test_local_pty_records_key_mapping(void);
int test_local_pty_records_fullscreen_modes(void);
int test_local_pty_records_mouse_modes(void);
int test_local_pty_mode_number_saturates(void);
int test_local_pty_powershell_settles_after_command_error(void);
int test_local_pty_ctrl_c_works_when_inherited_ignored(void);
int test_key_layout_records_ctrl_space(void);
int test_local_pty_open_ex_passes_pcon_flags(void);
int test_local_pty_console_probe_dumps(void);
int test_local_pty_resize_parity(void);
int test_local_pty_records_wide_columns(void);
int nspty_wide_probe_main(void);
int nspty_key_dump_main(void);
int nspty_mouse_probe_main(void);
int nsprobe_console_main(const char *scenario, const char *dump_path);

/* ---- why the ConPTY cases run in a re-executed child --------------------
 *
 * PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE only takes effect when the creating
 * process is not sitting in a console it inherited: a child then attaches to
 * that console in preference to the pseudo-console, and nothing reports an
 * error when it does -- CreateProcessW succeeds, the child's output goes to
 * the inherited console, and our pipe delivers only conhost's own 16
 * opening bytes.
 *
 * Measured on this host (2026-09-22), the same code each time, `cmd.exe /c
 * echo` through a pseudo-console:
 *
 *   creating process                                  bytes read
 *   ----------------------------------------------    ----------
 *   GUI subsystem, no console (nutshell.exe)              83  attached
 *   console subsystem, its own fresh console              83  attached
 *   console subsystem, inheriting MSYS2's terminal        16  NOT attached
 *   ... plus DETACHED_PROCESS (no console at all)          0  nothing runs
 *
 * The product is unaffected: nutshell.exe is `-mwindows`, a GUI process with
 * no console of its own -- the first row, and the reason the spec says so in
 * section 3. This harness is a console program normally started from an
 * MSYS2 shell, which is itself a pseudo-console: the third row. So it
 * re-executes itself once, and the child swaps the console it inherited for
 * a fresh hidden one of its own before opening any pseudo-console.
 *
 * The child's results come back in a file rather than on stdout, because
 * every way of redirecting stdout defeats the attach again: AllocConsole
 * re-binds the CRT's standard streams to the new console, and freopen() on
 * stdout re-binds STD_OUTPUT_HANDLE, which puts us back in row three. So the
 * cases write to a plain FILE (test_local_pty.c's nspty_report), which
 * touches no standard handle, and the parent prints it.
 */

#define PTY_CHILD_FLAG "--pty-child"
/* test_local_pty_records_key_mapping runs this executable again, under a
 * pseudo-console, as the program whose console input it records. */
#define KEY_DUMP_FLAG  "--dump-keys"
/* test_local_pty_records_mouse_modes runs this executable again as a console
 * program that enables mouse input. */
#define MOUSE_PROBE_FLAG "--mouse-probe"
/* test_local_pty_console_probe_dumps (and the resize parity case) run this
 * executable again as the console program whose buffer they read back. */
#define CONSOLE_PROBE_FLAG "--console-probe"
/* test_local_pty_records_wide_columns runs this executable again as a console
 * program that prints a wide and a variation-selector character. */
#define WIDE_PROBE_FLAG "--wide-probe"
#define PTY_CASE_COUNT 14

struct PtyCase { const char *name; int (*fn)(void); };

static int run_pty_cases(void)
{
    static const struct PtyCase CASES[] = {
        { "test_local_pty_echo_through_cmd", test_local_pty_echo_through_cmd },
        { "test_local_pty_close_with_sleeping_grandchild",
          test_local_pty_close_with_sleeping_grandchild },
        { "test_local_pty_records_opening_bytes",
          test_local_pty_records_opening_bytes },
        { "test_local_pty_records_key_mapping",
          test_local_pty_records_key_mapping },
        { "test_local_pty_records_fullscreen_modes",
          test_local_pty_records_fullscreen_modes },
        { "test_local_pty_mode_number_saturates",
          test_local_pty_mode_number_saturates },
        { "test_local_pty_records_mouse_modes",
          test_local_pty_records_mouse_modes },
        { "test_local_pty_powershell_settles_after_command_error",
          test_local_pty_powershell_settles_after_command_error },
        { "test_local_pty_ctrl_c_works_when_inherited_ignored",
          test_local_pty_ctrl_c_works_when_inherited_ignored },
        { "test_key_layout_records_ctrl_space",
          test_key_layout_records_ctrl_space },
        { "test_local_pty_open_ex_passes_pcon_flags",
          test_local_pty_open_ex_passes_pcon_flags },
        { "test_local_pty_console_probe_dumps",
          test_local_pty_console_probe_dumps },
        { "test_local_pty_resize_parity", test_local_pty_resize_parity },
        { "test_local_pty_records_wide_columns",
          test_local_pty_records_wide_columns },
    };
    int failed = 0;
    for (size_t i = 0; i < sizeof(CASES) / sizeof(CASES[0]); i++) {
        fprintf(nspty_report, "[RUN ] %s\n", CASES[i].name);
        fflush(nspty_report);
        int rc = CASES[i].fn();
        failed += rc;
        fprintf(nspty_report, "[%s] %s\n", rc ? "FAIL" : "PASS", CASES[i].name);
        fflush(nspty_report);
    }
    return failed;
}

/* Adds the child's skips to this run's, from its summary line. */
static void count_pty_skips(const char *report)
{
    const char *p = strstr(report, "[pty child] Tests Run:");
    if (p) p = strstr(p, "Skipped: ");
    if (p) _tf_skipped += atoi(p + 9);
}

/* Spawn ourselves with a console of our own; print what the child said.
 * Returns the child's failure count, or -1 when it could not be started (the
 * caller then says so rather than failing the harness). A child that does not
 * finish, or that its watchdog ended, is a failure. */
static int spawn_pty_child(void)
{
    char self[MAX_PATH];
    if (GetModuleFileNameA(NULL, self, (DWORD)sizeof(self)) == 0u) return -1;

    char out_path[MAX_PATH * 2];
    char tmp_dir[MAX_PATH];
    DWORD n = GetTempPathA((DWORD)sizeof(tmp_dir), tmp_dir);
    if (n == 0u || n >= sizeof(tmp_dir)) return -1;
    (void)snprintf(out_path, sizeof(out_path), "%snutshell_wintest_pty_%lu.txt", tmp_dir,
                   (unsigned long)GetCurrentProcessId());
    DeleteFileA(out_path);

    char cmdline[MAX_PATH * 4];
    int written = snprintf(cmdline, sizeof(cmdline),
                           "\"%s\" " PTY_CHILD_FLAG " \"%s\"", self, out_path);
    if (written < 0 || (size_t)written >= sizeof(cmdline)) return -1;

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);

    if (!CreateProcessA(NULL, cmdline, NULL, NULL, FALSE,
                        CREATE_NO_WINDOW, NULL, NULL, &si, &pi))
        return -1;
    CloseHandle(pi.hThread);

    /* 300 s: the resize parity case alone opens eight pseudo-consoles. */
    DWORD wait_rc = WaitForSingleObject(pi.hProcess, 300000u);
    DWORD code = 1u;
    if (wait_rc == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hProcess);

    FILE *f = fopen(out_path, "rb");
    if (!f) {
        printf("[pty] could not read the child's report at %s\n", out_path);
    } else {
        static char buf[262144];
        size_t got = fread(buf, 1u, sizeof(buf) - 1u, f);
        buf[got] = '\0';
        fputs(buf, stdout);
        count_pty_skips(buf);
        while ((got = fread(buf, 1u, sizeof(buf) - 1u, f)) > 0u) {
            buf[got] = '\0';
            fputs(buf, stdout);
            count_pty_skips(buf);
        }
        fclose(f);
        DeleteFileA(out_path);
    }
    if (wait_rc != WAIT_OBJECT_0) {
        printf("[FAIL] ConPTY cases -- the child did not finish within 300 s\n");
        return 1;
    }
    return code == TF_WATCH_EXIT ? 1 : (int)code;
}

/* The ns_tip tests need comctl32 v6 (TTM_GETTEXT's buffer size, the V3
 * TOOLINFO size), as the exe gets from its manifest. Build an activation
 * context from the manifest, run the tests under it, and count one failure
 * when the manifest cannot be loaded rather than run them under v5. */
static int run_ns_tip_tests(void)
{
    ACTCTXA ac;
    memset(&ac, 0, sizeof(ac));
    ac.cbSize = sizeof(ac);
    ac.lpSource = "src\\ui\\nutshell.manifest";
    HANDLE ctx = CreateActCtxA(&ac);
    if (ctx == INVALID_HANDLE_VALUE) {
        printf("[FAIL] ns_tip: no activation context from "
               "src\\ui\\nutshell.manifest\n");
        _tf_failed += 1;
        return 1;
    }
    ULONG_PTR cookie = 0;
    if (!ActivateActCtx(ctx, &cookie)) {
        ReleaseActCtx(ctx);
        printf("[FAIL] ns_tip: ActivateActCtx failed\n");
        _tf_failed += 1;
        return 1;
    }
    int failed = 0;
    failed += test_settings_label_win_labels_fit_column();
    failed += test_ns_tip_win_create_styles();
    failed += test_ns_tip_win_notify_static_hits_client();
    failed += test_ns_tip_win_add_keeps_styles();
    failed += test_ns_tip_win_count_and_text();
    failed += test_ns_tip_win_rect_tool_moves();
    failed += test_ns_tip_win_pop_clears_anchor();
    failed += test_ns_label_win_disabled_is_not_etched();
    failed += test_ns_label_win_leaves_other_statics();
    failed += test_ns_show_win_paints_children_first();
    failed += test_clipboard_win_open_waits_for_a_brief_holder();
    failed += test_clipboard_win_open_gives_up_on_a_long_holder();
    DeactivateActCtx(0, cookie);
    ReleaseActCtx(ctx);
    return failed;
}

int main(int argc, char **argv)
{
    /* test_admin_pty_win.c runs this executable as the administrator helper. */
    if (admin_shell_is_helper(argc, argv)) return admin_helper_run(argc, argv);
    if (argc >= 2 && strcmp(argv[1], KEY_DUMP_FLAG) == 0)
        return nspty_key_dump_main();
    if (argc >= 2 && strcmp(argv[1], MOUSE_PROBE_FLAG) == 0)
        return nspty_mouse_probe_main();
    if (argc >= 2 && strcmp(argv[1], WIDE_PROBE_FLAG) == 0)
        return nspty_wide_probe_main();
    if (argc >= 4 && strcmp(argv[1], CONSOLE_PROBE_FLAG) == 0)
        return nsprobe_console_main(argv[2], argv[3]);
    if (argc >= 3 && strcmp(argv[1], PTY_CHILD_FLAG) == 0) {
        /* Re-executed half. Swap the inherited console for a fresh hidden
         * one, then open the report file -- in that order, and with fopen
         * rather than freopen(stdout), so no standard handle is touched
         * after the swap (see the note above). */
        FreeConsole();
        if (AllocConsole()) {
            HWND con = GetConsoleWindow();
            if (con) ShowWindow(con, SW_HIDE);
        }
        nspty_report = fopen(argv[2], "w");
        if (!nspty_report) return 99;
        tf_watch_set_report(nspty_report);
        int child_failed = run_pty_cases();
        tf_watch_print_slowest(nspty_report);
        tf_watch_stop();
        fprintf(nspty_report, "\n[pty child] Tests Run: %d, Failed: %d, Skipped: %d\n",
                _tf_run, _tf_failed, _tf_skipped);
        fclose(nspty_report);
        return child_failed;
    }

    /* Unbuffered, so that a run the watchdog ends shows the last [RUN ] line. */
    setvbuf(stdout, NULL, _IONBF, 0);
    int failed = 0;
    failed += test_icons_all_render_non_empty();
    failed += test_icons_render_at_multiple_sizes();
    failed += test_icons_speaker_renders();
    failed += test_icons_arrow_up_renders();
    failed += test_dpapi_win_round_trips();
    failed += test_dpapi_win_empty_is_refused();
    failed += test_dpapi_win_damaged_and_truncated_blobs_fail();
    failed += test_dpapi_win_small_buffer_takes_nothing();
    failed += test_md_render_win_measure_equals_paint_and_runs();
    failed += test_md_render_win_loose_list_numbers();
    failed += test_chat_select_win_runs_match_paint();
    failed += test_chat_select_win_callout_line();
    failed += test_chat_select_win_callout_ellipsis();
    failed += test_chat_select_win_thinking_pref_modes();
    failed += test_chat_select_win_thinking_compact_box();
    failed += test_chat_select_win_thinking_extended_box();
    failed += test_chat_select_win_thinking_drag_scrolls();
    failed += test_chat_select_win_thinking_thumb_drags();
    failed += test_chat_select_win_thinking_auto_follows_complete();
    failed += test_chat_select_win_thinking_click_cycles_and_anchors();
    failed += test_chat_select_win_thinking_mode_change_holds_reader_place();
    failed += test_chat_select_win_thinking_wheel_fits_goes_to_thread();
    failed += test_chat_select_win_thinking_wheel_streaming_box_takes_it();
    failed += test_chat_select_win_thinking_wheel_mode_change_place();
    failed += test_chat_select_win_thinking_wheel_rows_keep_own_state();
    failed += test_ai_input_set_get_roundtrip_win();
    failed += test_ai_input_paste_unicode_win();
    failed += test_ai_input_wm_char_wide_pump_win();
    failed += test_chat_select_win_mouse_and_keys();
    failed += test_chat_select_shift_right_extends_one_cluster_win();
    failed += test_chat_select_shift_down_extends_a_line_win();
    failed += test_chat_select_shift_down_keeps_the_column_win();
    failed += test_chat_select_shift_crosses_the_anchor_win();
    failed += test_chat_select_shift_down_through_clipped_thinking_win();
    failed += test_chat_select_highlight_lines_meet_win();
    failed += test_chat_select_win_query_word();
    failed += test_chat_select_win_drag_ignores_buttonless_move();
    failed += test_chat_select_win_short_list();
    failed += test_chat_select_win_risk_tag_words_fit();
    failed += test_clv_settings_card_paint();
    failed += test_clv_cmd_box_while_running();
    failed += test_clv_settings_multirow_card_has_no_tick_boxes();
    failed += test_chat_read_win_button_rows();
    failed += test_chat_read_win_painted_equals_measured();
    failed += test_chat_read_win_off_heights_unchanged();
    failed += test_chat_read_win_tail_busy_hides_last();
    failed += test_chat_read_win_tail_busy_off_no_relayout();
    failed += test_chat_read_win_click_posts_id();
    failed += test_chat_read_win_reading_draws_stop();
    failed += test_chat_read_win_button_moves_to_new_row();
    failed += test_chat_read_win_off_paints_as_never_on();
    failed += test_chat_replay_win_command_and_tool_rows_click();
    InitCommonControls();
    failed += test_ns_check_win_check_state_round_trips();
    failed += test_ns_check_win_click_toggles_and_paints();
    failed += test_ns_check_win_null_and_destroy_are_safe();
    failed += test_ns_check_win_switch_keys();
    failed += test_admin_pty_win_runs_a_shell();
    failed += test_admin_pty_win_ctrl_c_works_when_inherited_ignored();
    failed += test_admin_pty_win_close_ends_the_helper();
    failed += test_admin_pty_win_refused();
    failed += test_admin_pty_win_bad_shell_before_the_prompt();
    failed += test_admin_pty_win_stranger_is_sent_off();
    failed += test_admin_pty_win_helper_checks_the_tab();
    failed += test_admin_pty_win_helper_refuses_another_exe();
    failed += test_admin_pty_win_passes_the_full_path();
    failed += test_admin_pty_win_keeps_every_line();
    failed += test_admin_pty_win_typing_at_the_end_keeps_the_tail();
    failed += test_pw_reveal_win_press_shows_release_restores_mask();
    failed += test_pw_reveal_win_text_caret_selection_unchanged();
    failed += test_pw_reveal_win_capture_lost_masks();
    failed += test_pw_reveal_win_release_outside_masks();
    failed += test_pw_reveal_win_drag_off_masks_drag_back_reveals();
    failed += test_pw_reveal_win_mask_all_masks_descendants();
    failed += test_pw_reveal_win_emptied_while_revealed_masks();
    failed += test_pw_reveal_win_emptied_by_backspace();
    failed += test_pw_reveal_win_emptied_by_clear();
    failed += test_pw_reveal_win_emptied_by_replacesel();
    failed += test_pw_reveal_win_emptied_by_delete_key();
    failed += test_pw_reveal_win_unlisted_message_that_empties_field_masks();
    failed += test_pw_reveal_win_replaced_text_masks();
    failed += test_pw_reveal_win_eye_click_activates_and_no_context_menu();
    failed += test_pw_reveal_win_setfont_keeps_margin();
    failed += test_pw_reveal_win_empty_field_never_reveals();
    failed += test_pw_reveal_win_copy_blocked_while_revealed();
    failed += test_pw_reveal_win_eye_tracks_resize_and_margin();
    failed += test_pw_reveal_win_destroy_while_revealed_is_clean();
    failed += test_pw_prompt_win_activate_keeps_focus_on_field();
    failed += test_pw_prompt_win_save_ticked_ok_returns_one();
    failed += test_pw_prompt_win_save_unticked_ok_returns_zero();
    failed += test_pw_prompt_win_save_ticked_cancel_returns_zero();
    failed += test_own_window_ignores_other_threads();
    failed += test_notice_dlg_win_opens_with_class_caption_and_controls();
    failed += test_notice_dlg_win_no_action_button_when_action_empty();
    failed += test_notice_dlg_win_enter_on_ok_returns_zero_and_window_is_gone();
    failed += test_notice_dlg_win_escape_returns_zero();
    failed += test_notice_dlg_win_close_box_returns_zero();
    failed += test_notice_dlg_win_enter_on_focused_action_returns_one();
    failed += test_notice_dlg_win_tab_moves_ok_action_ok();
    failed += test_notice_dlg_win_tab_with_only_ok_stays_on_ok();
    failed += test_notice_dlg_win_owner_enable_state_is_restored();
    failed += test_notice_dlg_win_child_owner_disables_root();
    failed += test_notice_dlg_win_msg_shows_table_text();
    failed += test_notice_dlg_win_msg_bad_id_shows_nothing();
    failed += test_notice_dlg_win_wide_label_and_long_text_stay_inside();
    failed += test_notice_dlg_win_minimized_owner_centres_on_normal_position();
    failed += test_notice_dlg_win_close_hides_before_inner_loop_ends();
    failed += test_notice_dlg_win_single_notice_stays_visible_until_owner_enabled();
    failed += test_notice_dlg_win_held_enter_does_not_dismiss();
    failed += test_notice_dlg_ask_action_win();
    failed += test_notice_dlg_ask_ok_win();
    failed += test_notice_dlg_ask_escape_win();
    failed += test_notice_dlg_ask_three_buttons_win();
    failed += test_notice_dlg_ask_held_escape_win();
    failed += test_notice_dlg_show_escape_still_zero_win();
    failed += test_ai_approval_menu_absent_win();
    failed += test_ai_approval_menu_greyed_win();
    failed += test_ai_approval_menu_radio_win();
    failed += test_ai_approval_menu_ownerdraw_win();
    failed += test_ns_font_win_bold_is_cached_and_bold();
    failed += test_telnet_io_win_connect_ok_and_refused();
    failed += test_telnet_io_win_resolve_fails();
    failed += test_telnet_io_win_negotiates_and_logs_in();
    failed += test_telnet_io_win_eof_reports_closed();
    failed += test_telnet_io_win_reset_under_a_command();
    failed += test_telnet_io_win_queued_reports_a_stalled_peer();
    failed += test_telnet_io_win_serial_unique();
    failed += test_winhttp_open_refuses_while_off();
    failed += test_winhttp_open_opens_while_on();
    failed += test_voice_audio_start_stop();
    failed += test_voice_audio_start_refused_when_gate_off();
    failed += test_voice_audio_double_start_is_one_thread();
    failed += test_voice_audio_restart();
    failed += test_voice_audio_enumerate_defined();
    failed += test_voice_audio_capture_no_device_or_data();
    failed += test_voice_audio_bad_id_falls_back();
    failed += test_voice_audio_error_carries_generation();
    failed += test_voice_audio_queue_keeps_begin_and_end();
    failed += test_voice_audio_queue_grows_past_initial_capacity();
    failed += test_voice_audio_never_started();
    failed += test_voice_audio_test_capture_has_no_time_limit();
    failed += test_voice_audio_test_capture_keeps_no_samples();
    failed += test_voice_audio_ingest_applies_gain_live();
    failed += test_voice_audio_ingest_quiet_mic_not_all_zero();
    failed += test_voice_audio_set_gain_coalesces();
    failed += test_voice_audio_set_gain_after_begin_is_kept();
    failed += test_voice_audio_live_ingest_feeds_gained_samples();
    failed += test_voice_audio_conv_begin_headless();
    failed += test_voice_audio_conv_turn_posted();
    failed += test_voice_audio_conv_attach_live_feeds();
    failed += test_voice_audio_conv_hold_wipes();
    failed += test_voice_audio_conv_mode_listen_keeps_cutin_turn();
    failed += test_voice_audio_conv_preempted_is_reported();
    failed += test_voice_ptt_posted_keys();
    failed += test_voice_ptt_posted_right_shift();
    failed += test_voice_stt_refused_when_gate_off();
    failed += test_voice_stt_unresolvable_target();
    failed += test_voice_stt_cancel_unreachable();
    failed += test_voice_stt_cancel_all_idle();
    failed += test_voice_stt_retry_after_400_drops_language();
    failed += test_voice_stt_retry_twice_400_delivers_the_error();
    failed += test_voice_stt_no_retry_without_language_or_other_status();
    failed += test_voice_stt_cancel_closes_a_blocked_request();
    failed += test_voice_stt_gate_off_before_send_sends_nothing();
    failed += test_voice_stt_counts_one_open_per_upload();
    failed += test_voice_stt_long_transcript_delivered_whole();
    failed += test_voice_net_counts();
    failed += test_stt_upload_no_redirect();
    failed += test_stt_upload_policy_refused();
    failed += test_stt_upload_plain_still_works();
    failed += test_ai_stream_ex_wav_bytes();
    failed += test_ai_stream_ex_sse();
    failed += test_ai_stream_ex_statuses();
    failed += test_ai_stream_ex_no_redirect();
    failed += test_ai_stream_ex_cancel_hang();
    failed += test_ai_stream_ex_null_session();
    failed += test_ai_stream_ex_policy_refused();
    failed += test_ai_get_ex_reads_body();
    failed += test_ai_get_ex_no_redirect();
    failed += test_ai_get_ex_policy_refused();
    failed += test_ai_get_ex_body_cap();
    failed += test_ai_get_ex_no_session();
    failed += test_ai_post_ct_max_body_cap();
    failed += test_voice_net_list_kind();
    failed += test_ai_stream_ex_bad_recv_timeout();
    failed += test_ai_stream_ex_session_kept();
    failed += test_voice_lock_register_balances();
    failed += test_voice_lock_owners_share_registration();
    failed += test_voice_lock_is_lock_event();
    failed += test_voice_voices_read_hkcu();
    failed += test_voice_tts_widen_map();
    failed += test_voice_tts_gate_off();
    failed += test_voice_tts_start_quit_wine();
    failed += test_voice_tts_speak_events_wine();
    failed += test_voice_tts_sample_quits_itself();
    failed += test_voice_tts_speed_sets_rate_wine();
    failed += test_voice_tts_sample_replaces_the_old_one();
    failed += test_voice_voices_read_long_names();
    failed += test_voice_tts_exited_context_restarts();
    failed += test_voice_tts_reap_by_generation();
    failed += test_vconv_win_ends_ledger_zero();
    failed += test_vconv_win_activate_and_enable_pause();
    failed += test_vconv_win_full_turn();
    failed += test_vconv_win_stale_reply_events_ignored();
    failed += test_vconv_win_notice_once();
    failed += test_vconv_win_off_mid_reply();
    failed += test_vconv_win_events_after_their_moment_dropped();
    failed += test_voice_audio_conv_end_turn();
    failed += test_vread_win_ai_press_speaks();
    failed += test_vread_win_windows_waits_ready();
    failed += test_vread_win_gate_refuses();
    failed += test_vread_win_other_tokens_ignored();
    failed += test_vread_win_error_releases_then_fresh_start();
    failed += test_vread_win_start_refused_shows_error();
    failed += test_vread_win_late_error_of_first_keeps_second();
    failed += test_vread_win_resolve_reason();
    failed += test_vread_win_empty_text_does_nothing();
    failed += test_vread_win_settings_change_releases();
    failed += test_vread_win_mode_switch_releases();
    failed += test_vread_win_sample_stop_is_not_error();
    failed += test_vread_win_chat_change_stops();
    failed += test_vread_win_recording_disables_view();
    failed += test_vread_win_old_context_messages_dropped();
    failed += test_vread_win_no_context_gen_refuses();
    failed += test_vread_win_zero_context_gen_quits();
    failed += test_vread_win_stale_messages_before_new_context();
    failed += test_vread_win_set_ops_releases_held_context();
    failed += test_vread_win_set_ops_while_reading_other_table();
    failed += test_vread_win_exited_while_reading();
    failed += test_vread_win_exited_through_both_handlers();
    failed += test_vread_win_exited_while_idle();
    failed += test_vread_win_set_recording_stops_reading();
    failed += test_vread_win_apply_unchanged_keeps_reading();
    failed += test_vread_win_apply_switches_off_release();
    failed += test_vread_win_engine_change_between_presses();
    failed += test_vread_win_escape_then_ready_speaks_nothing();
    failed += test_vread_win_second_press_before_ready_speaks_second();
    failed += test_vread_win_kept_context_reused();
    failed += test_vread_win_session_reg_follows_reading();
    failed += test_vread_win_session_reg_refused_press_balanced();
    failed += test_vread_win_chat_gone_releases_context();
    failed += test_vread_win_chat_gone_while_idle_releases_context();
    failed += test_voice_render_null_plays_and_done();
    failed += test_voice_render_flush_then_old_data();
    failed += test_voice_render_gain();
    failed += test_voice_render_preempt();
    failed += test_voice_render_real_wine();
    failed += test_voice_audio_close_cannot_be_lost();
    failed += test_voice_render_end_without_data_done();
    failed += test_voice_render_speed_length_and_position();
    failed += test_voice_render_speed_owner();
    failed += test_voice_render_speed_underrun();
    failed += test_voice_render_speed_flush_and_duck();
    failed += test_voice_render_pending_keeps_order();
    failed += test_voice_ais_gate_off();
    failed += test_voice_ais_fake_done();
    failed += test_voice_ais_empty_chunk_fails();
    failed += test_voice_ais_stop_then_speak_no_old_audio();
    failed += test_voice_ais_gain_survives_open();
    failed += test_voice_ais_reopen_after_preempt();
    failed += test_voice_ais_preempt_while_playing();
    failed += test_voice_ais_done_guard_waits_for_progress();
    failed += test_voice_ais_dead_worker_never_pushes();
    failed += test_voice_ais_resolve_error_at_once();
    failed += test_voice_ais_sample_self_quits();
    failed += test_voice_ais_speed_applies_to_each_reply();
    failed += test_voice_ais_done_guard_at_slow_speed();
    failed += test_voice_ais_lost_chunk_done_still_ends();
    failed += test_voice_ais_partial_chunk_failure_offset();
    failed += test_voice_ais_same_reply_id_respeak();
    failed += test_voice_ais_chunk_cap_is_an_error();
    failed += test_voice_ais_quit_all_two_contexts();
    failed += test_voice_ais_custom_wav_done();
    failed += test_voice_ais_custom_no_key();
    failed += test_voice_ais_azure_wav();
    failed += test_voice_ais_eleven_pcm16();
    failed += test_voice_ais_google_whole_b64();
    failed += test_voice_ais_google_whole_fails();
    failed += test_voice_ais_minimax_whole_hex();
    failed += test_voice_ais_minimax_code_fatal();
    failed += test_voice_ais_minimax_bare_header_fails();
    failed += test_voice_ais_qwen_sse();
    failed += test_voice_ais_qwen_error_event();
    failed += test_voice_lists_fetch_200();
    failed += test_voice_lists_fetch_no_key();
    failed += test_voice_lists_fetch_bad_key_char();
    failed += test_voice_lists_fetch_401_stops();
    failed += test_voice_lists_fetch_302();
    failed += test_voice_lists_fetch_page_cap();
    failed += test_voice_lists_fetch_gate_off();
    failed += test_voice_lists_fetch_bad_shape();
    failed += test_voice_lists_fetch_siliconflow_second_pass_fails();
    failed += test_voice_lists_fetch_stt_two_rows();
    failed += test_voice_lists_fetch_cancel();
    failed += test_voice_combo_utf8_round_trip();
    failed += test_voice_combo_utf8_overflow_cuts();
    failed += test_ai_http_post_stream_ct_ex_no_session();
    failed += test_ai_http_post_stream_ct_ex_refuses_content_type();
    failed += test_voice_ais_mistral_sse();
    failed += test_voice_ais_mistral_capture();
    failed += test_voice_ais_sse_wav_then_error_event();
    failed += test_voice_ais_sse_error_fixture_is_format();
    failed += test_voice_ais_sse_done_only();
    failed += test_voice_ais_badrate_is_format();
    failed += test_voice_ais_endless_audio_capped();
    failed += test_voice_ais_request_time_capped();
    failed += test_voice_ais_not_wav_is_format();
    failed += test_voice_ais_http_302_redirect();
    failed += test_voice_ais_endless_error_body_capped();
    failed += test_voice_ais_second_header_fails();
    failed += test_voice_ais_empty_body_fails();
    failed += test_voice_ais_http_401();
    failed += test_voice_ais_http_429();
    failed += test_voice_ais_http_404_and_422();
    failed += test_voice_ais_oversized_line_fails();
    failed += test_voice_ais_mistral_no_done_fails();
    failed += test_voice_ais_partial_frame_fails();
    failed += test_voice_ais_quit_while_server_hangs();
    failed += test_voice_audio_conv_end_then_same_token_open();
    failed += test_vconv_win_send_while_hearing_batch();
    failed += test_vconv_win_send_while_hearing_live_link_fails_to_fallback();
    failed += test_vconv_win_ending_wipes_audio_keeps_words();
    failed += test_vconv_win_fallback_failed_note();
    failed += test_vconv_win_draft_cue_follows_the_box();
    failed += test_vconv_win_audio_lost_leaves_ending();
    failed += test_vconv_win_changed_chat_sends_and_speaks_nothing();
    failed += test_vconv_win_reply_after_duck_is_full_volume();
    failed += test_vconv_win_tts_error_quits_the_context();
    failed += test_vconv_win_panel_dialog_pauses();
    failed += test_vconv_win_speak_mode_follows_new_capture();
    failed += test_vconv_win_external_send();
    failed += test_vconv_win_external_send_keeps_words();
    failed += test_vconv_win_external_send_unducks();
    failed += test_vconv_win_new_reply_resets_times();
    failed += test_vconv_win_progress_keeps_long_reply();
    failed += test_vconv_win_notice_kept_if_ended_first();
    failed += test_vconv_win_end_never_dropped();
    failed += test_vconv_win_progress_throttled();
    failed += test_vconv_win_parked_end_wins();
    failed += test_vconv_win_old_echo_not_matched_while_new_reply_loads();
    failed += test_vconv_win_ai_engine_started();
    failed += test_vconv_win_ai_fallback_rest_of_reply();
    failed += test_vconv_win_ai_and_windows_fail();
    failed += test_vconv_win_ai_stale_error_ignored();
    failed += test_vconv_win_no_notice_with_ai();
    failed += test_vconv_win_ai_passing_retries();
    failed += test_vconv_win_ai_fatal_note_once();
    failed += test_vconv_win_ai_fatal_resolve();
    failed += test_vconv_win_ai_fatal_format();
    failed += test_vconv_win_ai_context_quit_on_voice_off();
    failed += test_vconv_win_ai_fallback_keeps_duck();
    failed += test_vconv_win_ai_start_failure_waits_for_speech();
    failed += test_vconv_win_ai_fatal_while_not_playing();
    failed += test_voice_ws_gate_off();
    failed += test_voice_ws_echo();
    failed += test_voice_ws_fragmented();
    failed += test_voice_ws_reject();
    failed += test_voice_ws_shutdown_wakes_receiver();
    failed += test_voice_ws_redirect_refused();
    failed += test_voice_ws_cancel_during_handshake();
    failed += test_voice_ws_send_and_receive_concurrently();
    failed += test_voice_live_openai_flow();
    failed += test_voice_live_mistral_flow();
    failed += test_voice_live_close_mid_handshake();
    failed += test_voice_live_server_drops();
    failed += test_voice_live_stale_token_feed();
    failed += test_voice_live_openai_final_waits_for_every_commit();
    failed += test_voice_live_openai_zero_commits_final_at_once();
    failed += test_voice_live_connect_refused_reports_status();
    failed += test_voice_live_start_refused_while_voice_off();
    failed += test_voice_live_ready_timeout();
    failed += test_voice_live_queue_overflow_fails_link();
    failed += test_voice_live_error_event_not_fatal();
    failed += test_voice_live_short_utterance_not_committed();
    failed += test_voice_live_exit_wakes_ui();
    failed += test_ai_http_post_ct_rejects_bad_content_type();
    failed += test_ai_http_chat_stream_never_follows_a_redirect();
    failed += test_ai_http_post_never_follows_a_redirect();
    failed += test_ai_http_post_ct_never_follows_a_redirect();
    failed += test_ai_http_chat_refused_redirect_policy_sends_nothing();
    failed += test_ai_http_chat_stream_whole_reply_in_chunks();
    failed += test_ai_http_chat_stream_cut_off_reply();
    failed += test_ai_http_chat_stream_http_error_with_body();
    failed += test_ai_http_chat_stream_stop_mid_reply();
    failed += test_ai_http_chat_stream_slow_server();
    failed += test_ai_http_chat_error_body_fills_the_buffer();
    failed += test_ai_http_chat_error_body_cut_on_a_character();
    failed += test_ai_http_chat_long_tools_400_gives_the_hint();
    failed += test_thread_join_all_finish();
    failed += test_thread_join_is_bounded();
    failed += test_thread_join_full_list_closes_handle();
    failed += test_ai_nc_fire_wakes_blocked_winhttp_call();
    failed += test_ns_slider_win_keys_and_notify();
    failed += test_ns_slider_win_reads_as_trackbar();
    failed += test_ns_draw_level_meter_win_zones_fill_and_hold();
    failed += test_ns_draw_key_win_lip_pressed_and_disabled();
    failed += test_ns_draw_key_win_buffer_is_one_step();
    failed += run_ns_tip_tests();
    failed += test_session_log_locked_file_fails_and_is_due_once();
    failed += test_private_file_new_log_is_private();
    failed += test_private_file_existing_log_keeps_its_permissions();
    failed += test_private_file_appends_and_can_be_read_while_open();
    failed += test_private_file_missing_folder_reads_as_before();
    failed += test_private_file_without_acls_still_logs();
    failed += test_private_file_folders();
    failed += test_private_file_debug_log_platform();
    failed += test_private_file_on_a_server_that_does_not_know_the_user();
    failed += test_private_file_refused_log_is_left_alone();
    failed += test_private_file_folder_on_such_a_server_is_usable();
    failed += test_renderer_pair_draws_one_glyph_win();
    failed += test_origin_margin_bar_and_gap_pixels();
    failed += test_origin_margin_adjacent_split();
    failed += test_origin_margin_192_dpi_same_shape();
    failed += test_origin_margin_no_runs_all_bg();
    failed += test_renderer_symbol_overhangs_blank_cell_win();
    failed += test_renderer_overhang_survives_run_repaint_win();
    failed += test_renderer_c1_cell_draws_blank_win();
    failed += test_renderer_no_linked_glyph_slice_win();
    failed += test_renderer_mark_over_whole_pair_win();

    failed += test_ai_panel_runs_a_card_into_its_own_tab();
    failed += test_ai_panel_stop_types_nothing_more();
    failed += test_ai_panel_tab_switch_leaves_the_queue_behind();
    failed += test_ai_panel_two_queues_never_mix();
    failed += test_ai_panel_lost_session_ends_the_queue();
    failed += test_ai_panel_quick_reconnect_ends_the_queue();
    failed += test_local_transports_are_numbered();
    failed += test_ai_panel_reconnect_ends_every_approved_card();
    failed += test_ai_panel_reconnect_in_the_background_ends_the_card();
    failed += test_ai_panel_background_card_goes_on_in_its_own_connection();
    failed += test_ai_panel_run_in_the_gap_is_not_for_the_next_connection();
    failed += test_ai_panel_reconnect_while_a_reply_streams();
    failed += test_ai_panel_replaced_transport_gets_nothing();
    failed += test_ai_panel_reconnect_answers_a_waiting_run_command();
    failed += test_ai_panel_auto_approve_asks_after_a_reconnect();
    failed += test_ai_panel_follow_up_vouches_for_its_own_connection();
    failed += test_ai_panel_a_click_vouches_for_the_new_connection();
    failed += test_ai_panel_every_ended_session_has_its_row();
    failed += test_ai_panel_refused_command_ends_the_queue();
    failed += test_ai_panel_refused_run_command_goes_on();
    failed += test_ai_panel_link_dies_under_a_command();
    failed += test_ai_panel_run_on_a_dead_link();
    failed += test_ai_panel_run_in_the_new_connection_is_not_stranded();
    failed += test_ai_panel_new_chat_drops_the_queue();
    failed += test_ai_panel_destroyed_with_a_queue();
    failed += test_ai_panel_tab_closed_with_a_queue();
    failed += test_ai_panel_tab_closed_while_a_reply_streams();
    failed += test_ai_panel_late_reply_of_a_closed_tab_is_dropped();
    failed += test_ai_panel_replies_land_in_their_own_tabs();
    failed += test_ai_panel_background_commands_wait_in_their_tab();
    failed += test_ai_panel_destroyed_while_a_reply_hangs();
    failed += test_ai_panel_new_chat_while_a_reply_streams();
    failed += test_ai_panel_mixed_card_waits_then_runs_in_order();
    failed += test_ai_panel_unticked_row_of_a_mixed_card_does_not_run();
    failed += test_ai_panel_deny_all_of_a_mixed_card_runs_nothing();
    failed += test_ai_panel_auto_approved_card_runs_at_once();
    failed += test_ai_panel_held_row_makes_the_card_wait();
    failed += test_ai_panel_approved_row_waits_for_the_last_decision();
    failed += test_ai_panel_lowered_level_leaves_an_undecided_card();
    failed += test_ai_panel_mixed_card_outlives_its_connection();
    failed += test_ai_panel_policy_answer_dies_with_its_tab();
    tf_watch_stop();   /* the child has its own, and this side its 300 s wait */
    printf("\n[pty] re-executing with a console of our own "
           "(see win_runner.c for why)\n");
    int pty_failed = spawn_pty_child();
    if (pty_failed < 0) {
        printf("[SKIP] ConPTY cases -- could not re-execute this harness\n");
        _tf_run += PTY_CASE_COUNT;               /* counted: each case is a skip */
        _tf_skipped += PTY_CASE_COUNT;
    } else {
        failed += pty_failed;
        _tf_run += PTY_CASE_COUNT;
        _tf_failed += pty_failed;
    }

    printf("\n");
    tf_watch_print_slowest(stdout);
    printf("Tests Run: %d, Failed: %d, Skipped: %d\n", _tf_run, _tf_failed, _tf_skipped);
    return failed ? 1 : 0;
}

#endif /* _WIN32 */
