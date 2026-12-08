include_guard(GLOBAL)

function(z_stage_hub_fixtures target)
  z_stage_zum_binaries("${target}")
  foreach(entry IN ITEMS ztchubtest hub-fixture hub-agent hub-routing hub-publishers)
    set_property(TARGET "${target}" APPEND PROPERTY Z_TAP_FILES
      "${PROJECT_SOURCE_DIR}/ztc/itest/${entry}" "ztc/itest/${entry}")
  endforeach()
  foreach(entry IN ITEMS zum-fixture fixture-auth fixture-io)
    set_property(TARGET "${target}" APPEND PROPERTY Z_TAP_FILES
      "${PROJECT_SOURCE_DIR}/zum/itest/${entry}" "zum/itest/${entry}")
  endforeach()
  set_property(TARGET "${target}" APPEND PROPERTY Z_TAP_FILES
    "${PROJECT_SOURCE_DIR}/zi/itest/line-process" zi/itest/line-process)
  set_property(TEST "${target}" APPEND PROPERTY ENVIRONMENT
    "Z_ZI_RESIDUE_MODULE=${PROJECT_SOURCE_DIR}/zi/itest/residue/node-residue" "ZUM_RESIDUE_DATABASES=1")
endfunction()
