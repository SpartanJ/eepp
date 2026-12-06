if [[ $ETERM_ZDOTDIR_SET == 1 ]]; then
    export ZDOTDIR=$ETERM_ORIGINAL_ZDOTDIR
else
    unset ZDOTDIR
fi
unset ETERM_ZDOTDIR_SET ETERM_ORIGINAL_ZDOTDIR
typeset __eterm_startup_dir=$ETERM_INTEGRATION_DIR
unset ETERM_INTEGRATION_DIR
# macOS /etc/zshrc derives HISTFILE from the temporary ZDOTDIR before this shim runs.
# Restore that default to the user's directory before loading their own overrides.
if [[ $HISTFILE == "$__eterm_startup_dir/zsh/.zsh_history" ]]; then
    HISTFILE=${ZDOTDIR:-$HOME}/.zsh_history
fi
# The global compinit skipped in .zshenv, now with the user's ZDOTDIR. A value set by a login
# profile replaced the marker and is the user's choice; so is a profile that turned GLOBAL_RCS off,
# which skipped the global zshrc and its compinit.
if [[ ${skip_global_compinit-} == __eterm_deferred ]]; then
    unset skip_global_compinit
    if [[ -o globalrcs ]]; then
        autoload -U compinit
        compinit
    fi
fi
# The cache compinit writes by default, from startup files that ran it with the temporary ZDOTDIR.
rm -f -- "$__eterm_startup_dir/zsh/.zcompdump" "$__eterm_startup_dir/zsh/.zcompdump.zwc" 2>/dev/null
[[ ! -r ${ZDOTDIR-$HOME}/.zshrc ]] || source "${ZDOTDIR-$HOME}/.zshrc"
if [[ ${ETERM_SHELL_INTEGRATION-1} != 0 ]]; then
    source "$__eterm_startup_dir/directory-reporting.sh"
    autoload -Uz add-zsh-hook
    add-zsh-hook precmd __eterm_report_working_directory
    add-zsh-hook chpwd __eterm_report_working_directory
fi
if [[ ${ETERM_SHELL_INTEGRATION-1} != 0 && -n ${ETERM_HARNESS_DIRECTORY-} ]]; then
    source "$__eterm_startup_dir/harness-session.sh"
fi
unset __eterm_startup_dir
if [[ ${ETERM_SHELL_INTEGRATION-1} != 0 && -n ${ETERM_PROGRAM_RESUME_HELPER-} ]]; then
    command "$ETERM_PROGRAM_RESUME_HELPER" --program-resume
    unset ETERM_PROGRAM_RESUME ETERM_PROGRAM_RESUME_HELPER ETERM_PROGRAM_RESUME_PARENT
fi
