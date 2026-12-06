# Restore parser bodies

Reviewed the Zu, Zm, Zt, Ze, and Zf changes in the 20 commits ending at `c47542513`. In that commit, the configuration scan callback and the nested TOML and YAML parser implementations were rewritten to work around false `friend_member_access` findings. Restored those bodies and verified the three translation units with the corrected check. [ZfCf](../../../zf/src/ZfCf.cc) · [ZfTOML](../../../zf/src/ZfTOML.cc) · [ZfYAML](../../../zf/src/ZfYAML.cc)
