"""Typed direct imports whose actual target depends on the loaded PS1 bank."""
from llvm_guest import inspect, validate_c_abi
ENTRIES = {'NameEntry_Main': (0x8016AA6C, False),
           'CampaignMap_SetLocation': (0x8016866C, True),
           'FreeDuel_Entry': (0x80168FB4, False),
           'DuelEffect_DispatchRequest': (0x801462B0, 'effect')}

def validate_signature(name, signature, aapcs64=False):
    validate_c_abi(name, signature)
    # The duel effect bank's entry as upstream declares it
    # (overlays/duel_effects/dispatch.h): the effect and its phase as words,
    # the work buffer and the request as pointers.
    expected = ([('i32', False), ('i32', False), ('ptr', False), ('ptr', False)]
                if name == 'DuelEffect_DispatchRequest' else
                [('i32', False)] if ENTRIES[name][1] else [])
    actual = [(parameter['kind'], parameter['signext'])
              for parameter in signature['parameters']]
    # Darwin's ARM64 ABI has the caller sign-extend narrow arguments;
    # AAPCS64 (Android, aapcs64=True) leaves that to the callee, so clang
    # marks no parameter there and the bridge, built for the same target,
    # agrees. Darwin keeps the strict check.
    if aapcs64:
        expected = [(kind, False) for kind, _ in expected]
    if (signature['result'] != 'void' or signature['variadic'] or
            actual != expected):
        raise ValueError(f'Unsupported direct overlay entry signature: {name}: {signature}')


def validate_declaration(name, module_ir):
    signature = inspect(module_ir)['signatures'].get(name)
    if signature is None:
        raise ValueError('Missing direct overlay entry signature: ' + name)
    validate_signature(name, signature)

def emit_bridge(name):
    if name == 'DuelEffect_DispatchRequest':
        # Only pointers to the request pass through: its tag is enough, and no
        # game header (with the Psy-Q ones under it) comes into the tables.
        return ('#include <stdint.h>\nstruct DuelEffectRequest;\n'
                'extern void Memories_DuelEffectControl(short, short, int, struct DuelEffectRequest *);\n'
                'void DuelEffect_DispatchRequest(int id, int state, void *buffer, struct DuelEffectRequest *request) '
                '{ Memories_DuelEffectControl((short)id, (short)state, (int)(uintptr_t)buffer, request); }\n')
    address, takes_index = ENTRIES[name]
    argument = 'int32_t index' if takes_index else 'void'
    pointer_argument = 'int32_t' if takes_index else 'void'
    call = 'index' if takes_index else ''
    return f'void {name}({argument}) {{ ((void (*)({pointer_argument}))GuestRuntime_ResolveFunction((void *)(uintptr_t)0x{address:08x}u))({call}); }}\n'
