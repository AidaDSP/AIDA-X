#!/usr/bin/env python3

max_input_size = 3
input_sizes = tuple(range(1, max_input_size + 1))
recurrent_configs = [
    (('GRU', 'LSTM'), (8, 12, 16, 20, 24, 32, 40, 64, 80), 1),
    (('GRU', 'LSTM'), (8, 12, 16), 2),
    (('GRU', 'LSTM'), (8, 12, 16), 3),
]

model_variant_using_declarations = []
model_variant_types = []
model_type_checkers = []

def add_model(input_size, layer_type, hidden_size, num_layers, model_type):
    if num_layers == 1:
        model_type_alias = f'ModelType_{layer_type}_{hidden_size}_{input_size}'
    else:
        model_type_alias = f'ModelType_{layer_type}_{hidden_size}x{num_layers}_{input_size}'
    model_variant_using_declarations.append(f'using {model_type_alias} = {model_type};\n')
    model_variant_types.append(model_type_alias)

    checks = [f'json_layers.size() == {num_layers + 1}']
    for l in range(num_layers):
        checks.append(f'json_layers.at ({l}).at ("type").get<std::string>() == "{layer_type.lower()}"')
        checks.append(f'json_layers.at ({l}).at ("shape").back().get<int>() == {hidden_size}')
    checks.append(f'model_json.at ("in_shape").back().get<int>() == {input_size}')
    cond = ' && '.join(checks)

    model_type_checkers.append(f'''inline bool is_model_type_{model_type_alias} (const nlohmann::json& model_json) {{
    const auto& json_layers = model_json.at ("layers");
    return {cond};
}}\n\n''')

for layer_types, hidden_sizes, num_layers in recurrent_configs:
    for layer_type in layer_types:
        for hidden_size in hidden_sizes:
            for input_size in input_sizes:
                print(f'Setting up Model: {layer_type} w/ RNN dims {input_size} / {hidden_size} x {num_layers}, w/ I/O dims {input_size} / 1')

                layers = []
                for l in range(num_layers):
                    in_dim = input_size if l == 0 else hidden_size
                    layers.append(f'RTNeural::{layer_type}LayerT<float, {in_dim}, {hidden_size}, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>')

                layers.append(f'RTNeural::DenseT<float, {hidden_size}, 1>')
                layers_str = ', '.join(layers)

                model_type = f'RTNeural::ModelT<float, {input_size}, 1, {layers_str}>'
                add_model(input_size, layer_type, hidden_size, num_layers, model_type)

wavenet_topologies = ('A1', 'A2', 'A2Nano')

import os, sys
# Output goes to src/model_variant.hpp of this repository unless a path is given.
output_path = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "model_variant.hpp")

# Fast math approximations for recurrent layer activations (Order 7 odd-polynomial rational fit).
# Yields >55 dB SNR compared to exact transcendentals with 1.4x-2.5x speedup across architectures.
fast_maths_preamble = """
// ---------------------------------------------------------------------------------------------------------------------
// FastMathsProvider: Order 7 odd-polynomial rational approximations of tanh and sigmoid.
// Derived to minimize relative error within [-4.0, 4.0], achieving >55 dB SNR compared
// to exact standard library functions with 1.4x-2.5x speedup.
struct FastMathsProvider
{
    static float tanh(float x) noexcept
    {
        const float x_sq = x * x;
        const float y_5_7 = 0.00818199927912f + 0.000243153287690f * x_sq;
        const float y_3_5_7 = 0.166769941467f + y_5_7 * x_sq;
        const float y_1_3_5_7 = 1.0f + y_3_5_7 * x_sq;
        const float p = x * y_1_3_5_7;
        return p / std::sqrt(p * p + 1.0f);
    }

    static float sigmoid(float x) noexcept
    {
        const float x_sq = x * x;
        const float y_5_7 = 0.000255174491559f + 1.90805380557e-6f * x_sq;
        const float y_3_5_7 = 0.0208503675870f + y_5_7 * x_sq;
        const float y_1_3_5_7 = 0.5f + y_3_5_7 * x_sq;
        const float p = x * y_1_3_5_7;
        return 0.5f * (p / std::sqrt(p * p + 1.0f)) + 0.5f;
    }

    static float exp(float x) noexcept
    {
        return std::exp(x);
    }

    template <typename Matrix>
    static auto tanh(const Matrix& x)
    {
        return x.unaryExpr([](typename Matrix::Scalar v) {
            return FastMathsProvider::tanh(v);
        });
    }

    template <typename Matrix>
    static auto sigmoid(const Matrix& x)
    {
        return x.unaryExpr([](typename Matrix::Scalar v) {
            return FastMathsProvider::sigmoid(v);
        });
    }

    template <typename Matrix>
    static auto exp(const Matrix& x)
    {
        return x.array().exp();
    }
};
"""

# WaveNet models. RTNeural sizes them at compile time, so each supported topology is listed once per input size
# (audio + 0, 1 or 2 knobs). A model file that matches none of them is rejected by RTNeural's checks.
wavenet_preamble = """
// ---------------------------------------------------------------------------------------------------------------------
// WaveNet models, see utils/generate_variant_hpp.py. The shim gives them the input_size/output_size of the recurrent
// models, plus the number of samples of silence needed to fill their history (the receptive field).
//
//  A1: NAM "standard" topology as converted by modelToRTNeural.py: 2 layer arrays (16 ch/head 8, then 8 ch/head 1),
//      kernel 3, dilations 1..512
//  A2: aida-x-train WaveNet "A2": 1 layer array, 8 ch, 23 layers, head kernel 16, leaky ReLU
using WaveNetKernelsA1 = RTNeural::wavenet::KernelSizes<3, 3, 3, 3, 3, 3, 3, 3, 3, 3>;
using WaveNetDilationsA1 = RTNeural::wavenet::Dilations<1, 2, 4, 8, 16, 32, 64, 128, 256, 512>;
using WaveNetKernelsA2 = RTNeural::wavenet::KernelSizes<6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 15, 15, 6, 6, 6, 6, 6, 6, 6>;
using WaveNetDilationsA2 = RTNeural::wavenet::Dilations<1, 3, 7, 17, 41, 101, 239, 1, 3, 7, 17, 41, 101, 239, 1, 13, 1, 3, 7, 17, 41, 101, 239>;

template <typename Model>
struct WaveNetShim : Model {
    static constexpr int input_size = Model::in_size;
    static constexpr int output_size = Model::out_size;
    static constexpr bool is_wavenet = true;
    static constexpr int warmup_samples = Model::get_receptive_field();
};

template <int N>
using WaveNetA1 = WaveNetShim<RTNeural::wavenet::WaveNetModelT<float, N,
    RTNeural::wavenet::WaveNetLayerArrayT<float, N, N, 8, 16, WaveNetKernelsA1, WaveNetDilationsA1>,
    RTNeural::wavenet::WaveNetLayerArrayT<float, 16, N, 1, 8, WaveNetKernelsA1, WaveNetDilationsA1, 1, 1, true>>>;

template <int N>
using WaveNetA2 = WaveNetShim<RTNeural::wavenet::WaveNetModelT<float, N,
    RTNeural::wavenet::WaveNetLayerArrayT<float, N, N, 1, 8, WaveNetKernelsA2, WaveNetDilationsA2, 16, 1, true,
                                          RTNeural::DefaultMathsProvider, RTNeural::PReLUActivationT<float, 8>>>>;

template <int N>
using WaveNetA2Nano = WaveNetShim<RTNeural::wavenet::WaveNetModelT<float, N,
    RTNeural::wavenet::WaveNetLayerArrayT<float, N, N, 1, 3, WaveNetKernelsA2, WaveNetDilationsA2, 16, 1, true,
                                          RTNeural::DefaultMathsProvider, RTNeural::PReLUActivationT<float, 3>>>>;

template <typename Model, typename = void>
struct is_wavenet_model : std::false_type {};
template <typename Model>
struct is_wavenet_model<Model, std::void_t<decltype(Model::is_wavenet)>> : std::true_type {};
template <typename Model>
inline constexpr bool is_wavenet_model_v = is_wavenet_model<Model>::value;
"""

wavenet_helpers = """/** Samples of silence a recurrent model without a stored initial state needs after reset() (legacy behaviour). */
#define LEGACY_RECURRENT_WARMUP_SAMPLES 2048

/** True when the first recurrent layer of a model file carries a settled initial state after its bias:
    LSTM weights = [kernel, recurrent, bias, h0, c0], GRU weights = [kernel, recurrent, bias, h0]. */
inline bool recurrent_model_has_initial_state (const nlohmann::json& model_json) {
    const auto& first_layer = model_json.at ("layers").at (0);
    const auto type = first_layer.at ("type").get<std::string>();
    const auto num_weight_arrays = first_layer.at ("weights").size();
    if (type == "lstm")
        return num_weight_arrays > 4;
    if (type == "gru")
        return num_weight_arrays > 3;
    return false;
}

inline bool model_is_wavenet (const nlohmann::json& model_json) {
    return model_json.contains ("architecture") && model_json.at ("architecture").get<std::string>() == "wavenet";
}

/** Creates AND loads a WaveNet variant: RTNeural checks the file's topology (layer arrays, channels, kernels,
    dilations, head, activation) against the compiled type and loads the weights, so a mismatch just tries the next
    one. */
template <typename ModelType>
inline bool try_wavenet_model (const nlohmann::json& model_json, ModelVariantType& model) {
    model.emplace<ModelType>();
    return RTNeural::json_parser::loadWaveNetModel<float> (model_json, std::get<ModelType> (model));
}

inline bool custom_wavenet_model_creator (const nlohmann::json& model_json, ModelVariantType& model) {
    const auto input_size = model_json.at ("in_shape").back().get<int>();
    bool ok = false;
@@WAVENET_TRIES@@
    if (! ok)
        model.emplace<NullModel>();
    return ok;
}

/** Loads the weights of a model that custom_model_creator() has just created (WaveNet ones are already loaded). */
template <typename ModelType>
inline void load_model (ModelType& model, const nlohmann::json& model_json) {
    if constexpr (is_wavenet_model_v<ModelType>) {
        // loaded while being identified, see try_wavenet_model()
    }
    else if constexpr (! std::is_same_v<ModelType, NullModel>) {
        model.parseJson (model_json, true);
    }
}

/** Samples of silence to run, with the real knob values, after reset() so that the model starts settled.
    - WaveNet: the receptive field. reset() leaves zeros in the history, which is not the response to silence.
    - Recurrent, one input, with a settled initial state: none, reset() already returns to that state.
    - Recurrent without a stored state (legacy files), or with knobs (the stored state was settled with the knobs
      at their export default, not necessarily where the host restored them): the legacy warm-up. */
template <typename ModelType>
inline int model_warmup_samples (const nlohmann::json& model_json) {
    if constexpr (std::is_same_v<ModelType, NullModel>)
        return 0;
    else if constexpr (is_wavenet_model_v<ModelType>)
        return ModelType::warmup_samples;
    else
        return (ModelType::input_size == 1 && recurrent_model_has_initial_state (model_json)) ? 0 : LEGACY_RECURRENT_WARMUP_SAMPLES;
}

template <typename Layer, typename = void>
struct has_prepare_float : std::false_type {};

template <typename Layer>
struct has_prepare_float<Layer, std::void_t<decltype(std::declval<Layer&>().prepare(std::declval<float>()))>> : std::true_type {};

template <typename Layer>
inline void prepare_layer_samplerate (Layer& layer, float delaySamples) {
    if constexpr (has_prepare_float<Layer>::value)
        layer.prepare (delaySamples);
}

template <typename ModelType>
struct model_num_layers : std::integral_constant<std::size_t, 0> {};

template <typename T, int in_size, int out_size, typename... Layers>
struct model_num_layers<RTNeural::ModelT<T, in_size, out_size, Layers...>>
    : std::integral_constant<std::size_t, sizeof...(Layers)> {};

template <typename ModelType, std::size_t... Is>
inline void prepare_layers_samplerate (ModelType& model, float delaySamples, std::index_sequence<Is...>) {
    (prepare_layer_samplerate (model.template get<Is>(), delaySamples), ...);
}

/** Configures sample-rate correction (Cubic Lagrange interpolation) on recurrent layers
    whenever the host sample rate exceeds the model's native training sample rate. */
template <typename ModelType>
inline void prepare_model_samplerate (ModelType& model, double hostSampleRate, double modelSampleRate) {
    if constexpr (! std::is_same_v<ModelType, NullModel> && ! is_wavenet_model_v<ModelType>) {
        const float delaySamples = (modelSampleRate > 0.0 && hostSampleRate > modelSampleRate)
            ? static_cast<float> (hostSampleRate / modelSampleRate)
            : 1.0f;
        prepare_layers_samplerate (model, delaySamples, std::make_index_sequence<model_num_layers<ModelType>::value>{});
    }
}

"""

wavenet_tries = ''
for size in input_sizes:
    for topo in wavenet_topologies:
        alias = f'ModelType_WaveNet_{topo}_{size}'
        model_variant_using_declarations.append(f'using {alias} = WaveNet{topo}<{size}>;\n')
        model_variant_types.append(alias)
        wavenet_tries += f'    if (! ok && input_size == {size})\n        ok = try_wavenet_model<{alias}> (model_json, model);\n'
wavenet_helpers = wavenet_helpers.replace('@@WAVENET_TRIES@@\n', wavenet_tries)

with open(output_path, "w") as header_file:
    header_file.write('#include <type_traits>\n')
    header_file.write('#include <variant>\n')
    header_file.write('#include <RTNeural/RTNeural.h>\n')
    header_file.write('\n')

    header_file.write(f'#define MAX_INPUT_SIZE {max_input_size}\n')

    header_file.write('struct NullModel { static constexpr int input_size = 0; static constexpr int output_size = 0; };\n')
    header_file.write(fast_maths_preamble)
    header_file.write(wavenet_preamble)
    header_file.writelines(model_variant_using_declarations)
    header_file.write(f'using ModelVariantType = std::variant<NullModel,{",".join(model_variant_types)}>;\n')
    header_file.write('\n')

    header_file.writelines(model_type_checkers)

    header_file.write(wavenet_helpers)
    header_file.write('inline bool custom_model_creator (const nlohmann::json& model_json, ModelVariantType& model) {\n')
    header_file.write('    if (model_is_wavenet (model_json))\n        return custom_wavenet_model_creator (model_json, model);\n')
    if_statement = 'if'
    for type_checker, alias in zip(model_type_checkers, model_variant_types):
        header_file.write(f'    {if_statement} (is_model_type_{alias} (model_json)) {{\n')
        header_file.write(f'        model.emplace<{alias}>();\n')
        header_file.write(f'        return true;\n')
        header_file.write('    }\n')
        if_statement = 'else if'
    header_file.write(f'    model.emplace<NullModel>();\n')
    header_file.write(f'    return false;\n')
    header_file.write('}\n')
