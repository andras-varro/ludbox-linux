#!/bin/sh
# shellcheck disable=SC2034  # sourced: the callers read ARCA_USER and ARCA_HOME
# arca-user.sh: the one home of the default user's name for shell code. Sourced, never executed.
# Everything else derives from the passwd entry, so a second user later needs no edit here:
#   ARCA_USER  login name of the user that runs the launcher and apps (override by environment)
#   ARCA_HOME  that user's home directory, from the passwd database (empty when the user does not exist)
#   ARCA_ROOT  (tests only) prefixes the passwd path
ARCA_USER=${ARCA_USER:-arca}
ARCA_HOME=$(awk -F: -v u="$ARCA_USER" '$1 == u { print $6; exit }' "${ARCA_ROOT:-}/etc/passwd" 2>/dev/null)
