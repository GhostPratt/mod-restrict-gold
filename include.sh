#!/usr/bin/env bash

## GETS THE CURRENT MODULE ROOT DIRECTORY
MOD_RESTRICT_GOLD_ROOT="$( cd "$( dirname "${BASH_SOURCE[0]}" )/" && pwd )"

source $MOD_RESTRICT_GOLD_ROOT"/conf/conf.sh.dist"

if [ -f $MOD_RESTRICT_GOLD_ROOT"/conf/conf.sh" ]; then
    source $MOD_RESTRICT_GOLD_ROOT"/conf/conf.sh"
fi
