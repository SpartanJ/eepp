# Restore the caller's ZDOTDIR before reading their configuration. Record changes it makes
# so login profiles and .zshrc are loaded from the same location zsh would normally use.
if [[ $ETERM_ZDOTDIR_SET == 1 ]]; then
    export ZDOTDIR=$ETERM_ORIGINAL_ZDOTDIR
else
    unset ZDOTDIR
fi
unset ETERM_ZDOTDIR_SET ETERM_ORIGINAL_ZDOTDIR
[[ ! -r ${ZDOTDIR-$HOME}/.zshenv ]] || source "${ZDOTDIR-$HOME}/.zshenv"
if [[ -o interactive ]]; then
    # Global zshrc files that run compinit (openSUSE, Debian) would write its cache to the
    # temporary ZDOTDIR, inside eterm's resources. Skip it there with a marker value; .zshrc runs
    # it at the same point once ZDOTDIR is restored, unless a login profile set its own value.
    if [[ -z ${skip_global_compinit-} ]] && [[ -o globalrcs ]]; then
        local __eterm_rc
        for __eterm_rc in /etc/zshrc /etc/zsh/zshrc; do
            if [[ -r $__eterm_rc && "$(<$__eterm_rc)" == *skip_global_compinit* ]]; then
                skip_global_compinit=__eterm_deferred
                break
            fi
        done
        unset __eterm_rc
    fi
    if (( ${+ZDOTDIR} )); then
        export ETERM_ZDOTDIR_SET=1 ETERM_ORIGINAL_ZDOTDIR=$ZDOTDIR
    else
        export ETERM_ZDOTDIR_SET=0
    fi
    ZDOTDIR=$ETERM_INTEGRATION_DIR/zsh
fi
