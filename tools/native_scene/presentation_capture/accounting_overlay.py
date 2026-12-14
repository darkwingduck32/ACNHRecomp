"""Route payload-only NVN handlers to launch-exclusive command accounting."""

import re

from ..reference_capture.overlay import insert


SINGLE_COMMANDS = {
    'nvn_cmd.cpp': ('SetRenderTargets', 'SetViewport', 'SetScissor'),
    'nvn_state.cpp': (
        'BindProgram', 'BindUniformBuffer', 'BindStorageBuffer', 'BindTexture', 'BindVertexBuffer',
        'SetTexturePool', 'SetSamplerPool', 'UpdateUniformBuffer', 'BindVertexAttribState',
        'BindVertexStreamState', 'BindBlendState', 'BindColorState', 'BindChannelMaskState',
        'BindDepthStencilState', 'BindPolygonState', 'BindMultisampleState', 'SetBlendColor',
        'SetDepthRange', 'SetAlphaRef', 'DrawArrays', 'DrawArraysInstanced', 'DrawElements',
        'DrawElementsBaseVertex', 'DrawElementsInstanced',
    ),
    'nvn_raster.cpp': (
        'SetStencilRef', 'SetStencilMask', 'SetStencilValueMask', 'SetPolygonOffsetClamp',
        'SetDepthBounds', 'SetDepthClamp',
    ),
    'nvn_copy.cpp': ('CopyTextureToTexture', 'CopyBufferToTexture', 'CopyTextureToBuffer'),
    'nvn_binds.cpp': (
        'BindImage', 'DispatchCompute', 'DispatchComputeIndirect', 'SetRasterizerDiscard',
        'SetRenderEnable', 'SetRenderEnableConditional',
    ),
}


def route(text, name, handler):
    pattern = rf'^(NX_HLE\("nvnCommandBuffer{name}", )([^\n]+)\);$'
    matches = list(re.finditer(pattern, text, re.MULTILINE))
    if len(matches) != 1:
        raise ValueError(f'expected one registration for nvnCommandBuffer{name}')
    match = matches[0]
    original = match[2]
    replacement = f'{match[1]}(native_scene::exclusive::account_only() ? {handler} : {original}));'
    return text[:match.start()] + replacement + text[match.end():]


def patch_routes(text, unit):
    for name in SINGLE_COMMANDS[unit]:
        text = route(text, name, 'account_command')
    return text


def patch_binds(text):
    text = patch_routes(text, 'nvn_binds.cpp')
    for base in ('BindImages', 'BindTextures', 'BindUniformBuffers', 'BindStorageBuffers'):
        text = route(text, base, '(account_bindings<3, 4>)')
        text = route(text, base + 'Deferred', '(account_bindings<3, 4, true>)')
    text = route(text, 'BindVertexBuffers', '(account_bindings<2, 3>)')
    for name in ('SetViewports', 'SetScissors', 'SetDepthRanges'):
        text = route(text, name, 'account_viewport')
    return insert(text, 'void bind_ranges(CPU& c, Cmd::Op op) {', '''
template<int Count, int Array, bool Deferred = false>
void account_bindings(CPU& c) {
    const auto count = int32_t(c.x[Count]);
    if (count <= 0 || !c.x[Array]) return;
    if constexpr (Deferred) {
        static const bool deferred = std::getenv("NX_DEFERRED_BINDS") != nullptr;
        if (deferred) {
            account_command(c);
            return;
        }
    }
    account_commands(c, count);
}

void account_viewport(CPU& c) {
    if (c.x[1] == 0 && int32_t(c.x[2]) > 0 && c.x[3]) account_command(c);
}
''')
