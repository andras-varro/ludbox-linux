#!/bin/sh
# shellcheck disable=SC2034  # sourced: the callers read the variables
# arca-user.sh: the one home of the default user's name for shell code. Sourced, never executed.
# Everything else derives from the passwd entry, so a second user later needs no edit here:
#   ARCA_USER  login name of the user that runs the launcher and apps (override by environment)
#   ARCA_HOME  that user's home directory, from the passwd database (empty when the user does not exist)
#   ARCA_ROOT  (tests only) prefixes the passwd path
ARCA_USER=${ARCA_USER:-arca}
ARCA_HOME=$(awk -F: -v u="$ARCA_USER" '$1 == u { print $6; exit }' "${ARCA_ROOT:-}/etc/passwd" 2>/dev/null)
# The wine account of the default user runs Windows programs (the Wine Cellar), apart from the account
# that drives the launcher; per-user wine accounts later follow a name pattern, this is the default's.
#   ARCA_WINE_USER  login name of that account (override by environment)
#   ARCA_WINE_HOME  its home directory, from the passwd database
#   ARCA_MEDIA_GROUP  the group that shares USB sticks and the Windows installer folder
ARCA_WINE_USER=${ARCA_WINE_USER:-wine}
ARCA_WINE_HOME=$(awk -F: -v u="$ARCA_WINE_USER" '$1 == u { print $6; exit }' "${ARCA_ROOT:-}/etc/passwd" 2>/dev/null)
ARCA_MEDIA_GROUP=${ARCA_MEDIA_GROUP:-media}
