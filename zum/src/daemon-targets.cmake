include_guard(GLOBAL)

set(zumd_headers
  zumd.hh zumd_admin.hh zumd_authorize.hh
  zumd_db.hh zumd_discovery.hh zumd_secret.hh
  zumd_scope.hh zumd_identity_db.hh zumd_app_db.hh
  zumd_provider_db.hh zumd_key_db.hh zumd_request_db.hh
  zumd_db_ops.hh zumd_saga.hh zumd_saga_key_binding.hh
  zumd_saga_session_cleanup.hh zumd_saga_session_cleanup_data.hh zumd_saga_refresh_cleanup.hh
  zumd_saga_app_cleanup.hh zumd_saga_grant_cleanup.hh zumd_saga_secret_rekey.hh
  zumd_saga_ssf_delivery_add.hh zumd_saga_revoke.hh zumd_saga_revoke_result.hh
  zumd_saga_consent_code.hh zumd_saga_assignment_add.hh zumd_saga_catalog_publish.hh
  zumd_saga_admin_result.hh zumd_saga_admin_ops.hh zumd_saga_grant_delete.hh
  zumd_saga_enrollment.hh zumd_saga_credential_add.hh zumd_saga_recovery_start.hh
  zumd_saga_recovery_enroll.hh zumd_saga_code_family.hh zumd_saga_app_enrollment.hh
  zumd_saga_external_projection.hh zumd_saga_role_edit.hh zumd_saga_action_edit.hh
  zumd_saga_role_map_delete.hh zumd_saga_role_map_put.hh zumd_saga_role_add.hh
  zumd_saga_role_delete.hh zumd_saga_app_change.hh zumd_saga_user_edit.hh
  zumd_saga_cred_edit.hh zumd_saga_provider_edit.hh zumd_saga_client_edit.hh
  zumd_saga_key_retire.hh zumd_saga_client_access_state.hh zumd_saga_admin_access_state.hh
  zumd_saga_policy_put.hh zumd_saga_client_access_put.hh zumd_saga_admin_access_put.hh
  zumd_saga_provider_add.hh zumd_saga_user_invite.hh zumd_saga_client_add.hh
  zumd_saga_key_add.hh zumd_saga_app_action_add.hh zumd_saga_assignment_change.hh
  zumd_saga_cleanup_data.hh zumd_rekey.hh zumd_saga_image.hh
  zumd_catalog.hh zumd_revoke.hh zumd_ssf_db.hh
  zumd_http.hh zumd_jwt.hh zumd_oauth.hh
  zumd_oidc.hh zumd_passkey.hh zumd_request.hh
  zumd_server.hh zumd_session.hh zumd_token.hh
  zumd_webauthn.hh
)
list(APPEND zumd_headers zumd_daemon.hh)
foreach(header IN LISTS zumd_headers)
  configure_file("${CMAKE_CURRENT_LIST_DIR}/${header}" "${Z_BUILD_INCLUDE}/zof/${header}" COPYONLY)
endforeach()

set(zumd_sources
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
