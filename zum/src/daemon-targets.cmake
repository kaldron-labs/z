include_guard(GLOBAL)

set(zumd_headers
  zumd_issuer_tbl.hh
  zumd_app_tbl.hh
  zumd_user_tbl.hh
  zumd_cred_tbl.hh
  zumd_assignment_tbl.hh
  zumd_action_tbl.hh
  zumd_role_tbl.hh
  zumd_client_tbl.hh
  zumd_client_access_tbl.hh
  zumd_admin_access_tbl.hh
  zumd_provider_tbl.hh
  zumd_auth_policy_tbl.hh
  zumd_ext_identity_tbl.hh
  zumd_role_map_tbl.hh
  zumd_evidence_tbl.hh
  zumd_session_tbl.hh
  zumd_consent_tbl.hh
  zumd_grant_tbl.hh
  zumd_refresh_tbl.hh
  zumd_sign_key_tbl.hh
  zumd_idem_request_tbl.hh
  zumd_ssf_rx_tbl.hh
  zumd_ssf_delivery_tbl.hh
  zumd_saga_request.hh
  zumd_app_effects.hh
  zumd.hh zumd_admin.hh zumd_authorize.hh
  zumd_db.hh zumd_discovery.hh zumd_secret.hh
  zumd_scope.hh zumd_identity_db.hh zumd_app_db.hh
  zumd_provider_db.hh zumd_key_db.hh zumd_request_db.hh
  zumd_db_ops.hh zumd_saga.hh zumd_saga_key_binding.hh
  zumd_saga_session_cleanup.hh zumd_saga_session_del.hh zumd_saga_refresh_cleanup.hh
  zumd_saga_app_cleanup.hh zumd_saga_grant_cleanup.hh zumd_saga_secret_rekey.hh
  zumd_saga_ssf_delivery.hh zumd_saga_revoke.hh zumd_saga_revoke_result.hh
  zumd_saga_consent_code.hh zumd_saga_assignment_add.hh zumd_saga_catalog_publish.hh
  zumd_saga_admin_result.hh zumd_saga_admin_ops.hh zumd_saga_grant_delete.hh
  zumd_saga_enrollment.hh zumd_saga_credential_add.hh zumd_saga_recovery_start.hh
  zumd_saga_recovery_enroll.hh zumd_saga_code_family.hh zumd_saga_app_enrollment.hh
  zumd_saga_ext_projection.hh zumd_saga_role_edit.hh zumd_saga_action_edit.hh
  zumd_saga_role_map_delete.hh zumd_saga_role_map_put.hh zumd_saga_role_add.hh
  zumd_saga_role_delete.hh zumd_saga_app_change.hh zumd_saga_user_edit.hh
  zumd_saga_cred_edit.hh zumd_saga_provider_edit.hh zumd_saga_client_edit.hh
  zumd_saga_key_retire.hh zumd_saga_cli_acc_state.hh zumd_saga_admin_acc_state.hh
  zumd_saga_policy_put.hh zumd_saga_client_access.hh zumd_saga_admin_access.hh
  zumd_saga_provider_add.hh zumd_saga_user_invite.hh zumd_saga_client_add.hh
  zumd_saga_key_add.hh zumd_saga_app_action_add.hh zumd_saga_assign_change.hh
  zumd_saga_cleanup_data.hh zumd_rekey.hh zumd_saga_image.hh
  zumd_catalog.hh zumd_revoke.hh zumd_ssf_db.hh
  zumd_http.hh zumd_jwt.hh zumd_oauth.hh
  zumd_oidc.hh zumd_passkey.hh zumd_request.hh
  zumd_server.hh zumd_session.hh zumd_token.hh
  zumd_webauthn.hh
)
list(APPEND zumd_headers zumd_daemon.hh)
foreach(header IN LISTS zumd_headers)
  z_stage_header("${CMAKE_CURRENT_LIST_DIR}/${header}")
endforeach()

set(zumd_sources
  zumd_membership_effects.cc
  zumd_roles_effects.cc
  zumd_role_maps_effects.cc
  zumd_clients_effects.cc
  zumd_admin_access_effects.cc
  zumd_providers_effects.cc
  zumd_keys_effects.cc
  zumd_credentials_effects.cc
  zumd_recovery_effects.cc
  zumd_grants_effects.cc
  zumd_sessions_effects.cc
  zumd_delivery_effects.cc
  zumd_catalog_effects.cc
  zumd_bootstrap.cc zumd_daemon.cc zumd_daemon_admin.cc
  zumd_role_delete.cc zumd_core.cc zumd_admin.cc
  zumd_authorize.cc zumd_db.cc zumd_db_ops.cc zumd_schema.cc
  zumd_key_validation.cc zumd_saga_admin_ops.cc zumd_saga_catalog.cc
  zumd_saga_submit.cc zumd_saga_request.cc zumd_saga_key_binding.cc zumd_saga_session_cleanup.cc
  zumd_saga_refresh_cleanup.cc zumd_saga_app_cleanup.cc zumd_saga_grant_cleanup.cc
  zumd_saga_secret_rekey.cc zumd_saga_ssf_delivery_add.cc zumd_saga_revoke.cc
  zumd_saga_consent_code.cc zumd_saga_assignment_add.cc zumd_saga_catalog_publish.cc
  zumd_saga_enrollment.cc zumd_saga_credential_add.cc zumd_saga_recovery_start.cc
  zumd_saga_recovery_enroll.cc zumd_saga_code_family.cc zumd_saga_app_enrollment.cc
  zumd_saga_external_projection.cc zumd_saga_role_edit.cc zumd_saga_action_edit.cc
  zumd_saga_role_map_delete.cc zumd_saga_role_map_put.cc zumd_saga_role_add.cc
  zumd_saga_role_delete.cc zumd_saga_app_change.cc zumd_saga_user_edit.cc
  zumd_saga_cred_edit.cc zumd_saga_provider_edit.cc zumd_saga_client_edit.cc
  zumd_saga_key_retire.cc zumd_saga_client_access_state.cc zumd_saga_admin_access_state.cc
  zumd_saga_policy_put.cc zumd_saga_client_access_put.cc zumd_saga_admin_access_put.cc
  zumd_saga_provider_add.cc zumd_saga_user_invite.cc zumd_saga_client_add.cc
  zumd_saga_key_add.cc zumd_saga_app_action_add.cc zumd_saga_assignment_change.cc
  zumd_secret.cc zumd_rekey.cc zumd_discovery.cc
  zumd_jwt.cc zumd_oauth.cc zumd_oidc.cc
  zumd_passkey.cc zumd_request.cc zumd_server.cc
  zumd_session.cc zumd_token.cc zumd_webauthn.cc
  zumd_revoke.cc
)
list(TRANSFORM zumd_sources PREPEND "${CMAKE_CURRENT_LIST_DIR}/")
add_library(ZumDaemonSupport STATIC EXCLUDE_FROM_ALL ${zumd_sources})
z_target_build_options(ZumDaemonSupport)
target_include_directories(ZumDaemonSupport PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(ZumDaemonSupport PUBLIC Zum Zrest Zdb PRIVATE OpenSSL::Crypto)
