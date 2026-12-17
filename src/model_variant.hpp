#include <type_traits>
#include <variant>
#include <RTNeural/RTNeural.h>

#define MAX_INPUT_SIZE 3
struct NullModel { static constexpr int input_size = 0; static constexpr int output_size = 0; };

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
using ModelType_GRU_8_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_12_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_16_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_20_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_GRU_20_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_GRU_20_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_GRU_24_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_GRU_24_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_GRU_24_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_GRU_32_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_GRU_32_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_GRU_32_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_GRU_40_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_GRU_40_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_GRU_40_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_GRU_64_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_GRU_64_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_GRU_64_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_GRU_80_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_GRU_80_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_GRU_80_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_LSTM_8_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_12_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_16_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_20_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_LSTM_20_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_LSTM_20_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 20, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 20, 1>>;
using ModelType_LSTM_24_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_LSTM_24_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_LSTM_24_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 24, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 24, 1>>;
using ModelType_LSTM_32_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_LSTM_32_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_LSTM_32_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 32, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 32, 1>>;
using ModelType_LSTM_40_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_LSTM_40_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_LSTM_40_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 40, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 40, 1>>;
using ModelType_LSTM_64_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_LSTM_64_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_LSTM_64_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 64, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 64, 1>>;
using ModelType_LSTM_80_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_LSTM_80_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_LSTM_80_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 80, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 80, 1>>;
using ModelType_GRU_8x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_12x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_16x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_8x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_12x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_16x2_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16x2_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16x2_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_8x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_8x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_GRU_12x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_12x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_GRU_16x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::GRULayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::GRULayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_GRU_16x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::GRULayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::GRULayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_8x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_8x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 8, 8, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 8, 1>>;
using ModelType_LSTM_12x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_12x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 12, 12, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 12, 1>>;
using ModelType_LSTM_16x3_1 = RTNeural::ModelT<float, 1, 1, RTNeural::LSTMLayerT<float, 1, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16x3_2 = RTNeural::ModelT<float, 2, 1, RTNeural::LSTMLayerT<float, 2, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_LSTM_16x3_3 = RTNeural::ModelT<float, 3, 1, RTNeural::LSTMLayerT<float, 3, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::LSTMLayerT<float, 16, 16, RTNeural::SampleRateCorrectionMode::CubicInterp, FastMathsProvider>, RTNeural::DenseT<float, 16, 1>>;
using ModelType_WaveNet_A1_1 = WaveNetA1<1>;
using ModelType_WaveNet_A2_1 = WaveNetA2<1>;
using ModelType_WaveNet_A2Nano_1 = WaveNetA2Nano<1>;
using ModelType_WaveNet_A1_2 = WaveNetA1<2>;
using ModelType_WaveNet_A2_2 = WaveNetA2<2>;
using ModelType_WaveNet_A2Nano_2 = WaveNetA2Nano<2>;
using ModelType_WaveNet_A1_3 = WaveNetA1<3>;
using ModelType_WaveNet_A2_3 = WaveNetA2<3>;
using ModelType_WaveNet_A2Nano_3 = WaveNetA2Nano<3>;
using ModelVariantType = std::variant<NullModel,ModelType_GRU_8_1,ModelType_GRU_8_2,ModelType_GRU_8_3,ModelType_GRU_12_1,ModelType_GRU_12_2,ModelType_GRU_12_3,ModelType_GRU_16_1,ModelType_GRU_16_2,ModelType_GRU_16_3,ModelType_GRU_20_1,ModelType_GRU_20_2,ModelType_GRU_20_3,ModelType_GRU_24_1,ModelType_GRU_24_2,ModelType_GRU_24_3,ModelType_GRU_32_1,ModelType_GRU_32_2,ModelType_GRU_32_3,ModelType_GRU_40_1,ModelType_GRU_40_2,ModelType_GRU_40_3,ModelType_GRU_64_1,ModelType_GRU_64_2,ModelType_GRU_64_3,ModelType_GRU_80_1,ModelType_GRU_80_2,ModelType_GRU_80_3,ModelType_LSTM_8_1,ModelType_LSTM_8_2,ModelType_LSTM_8_3,ModelType_LSTM_12_1,ModelType_LSTM_12_2,ModelType_LSTM_12_3,ModelType_LSTM_16_1,ModelType_LSTM_16_2,ModelType_LSTM_16_3,ModelType_LSTM_20_1,ModelType_LSTM_20_2,ModelType_LSTM_20_3,ModelType_LSTM_24_1,ModelType_LSTM_24_2,ModelType_LSTM_24_3,ModelType_LSTM_32_1,ModelType_LSTM_32_2,ModelType_LSTM_32_3,ModelType_LSTM_40_1,ModelType_LSTM_40_2,ModelType_LSTM_40_3,ModelType_LSTM_64_1,ModelType_LSTM_64_2,ModelType_LSTM_64_3,ModelType_LSTM_80_1,ModelType_LSTM_80_2,ModelType_LSTM_80_3,ModelType_GRU_8x2_1,ModelType_GRU_8x2_2,ModelType_GRU_8x2_3,ModelType_GRU_12x2_1,ModelType_GRU_12x2_2,ModelType_GRU_12x2_3,ModelType_GRU_16x2_1,ModelType_GRU_16x2_2,ModelType_GRU_16x2_3,ModelType_LSTM_8x2_1,ModelType_LSTM_8x2_2,ModelType_LSTM_8x2_3,ModelType_LSTM_12x2_1,ModelType_LSTM_12x2_2,ModelType_LSTM_12x2_3,ModelType_LSTM_16x2_1,ModelType_LSTM_16x2_2,ModelType_LSTM_16x2_3,ModelType_GRU_8x3_1,ModelType_GRU_8x3_2,ModelType_GRU_8x3_3,ModelType_GRU_12x3_1,ModelType_GRU_12x3_2,ModelType_GRU_12x3_3,ModelType_GRU_16x3_1,ModelType_GRU_16x3_2,ModelType_GRU_16x3_3,ModelType_LSTM_8x3_1,ModelType_LSTM_8x3_2,ModelType_LSTM_8x3_3,ModelType_LSTM_12x3_1,ModelType_LSTM_12x3_2,ModelType_LSTM_12x3_3,ModelType_LSTM_16x3_1,ModelType_LSTM_16x3_2,ModelType_LSTM_16x3_3,ModelType_WaveNet_A1_1,ModelType_WaveNet_A2_1,ModelType_WaveNet_A2Nano_1,ModelType_WaveNet_A1_2,ModelType_WaveNet_A2_2,ModelType_WaveNet_A2Nano_2,ModelType_WaveNet_A1_3,ModelType_WaveNet_A2_3,ModelType_WaveNet_A2Nano_3>;

inline bool is_model_type_ModelType_GRU_8_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_8_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_8_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_12_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_12_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_12_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_16_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_16_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_16_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_20_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_20_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_20_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_24_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_24_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_24_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_32_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_32_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_32_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_40_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_40_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_40_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_64_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_64_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_64_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_80_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_80_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_80_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_8_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_8_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_8_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_12_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_12_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_12_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_16_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_16_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_16_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_20_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_20_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_20_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 20 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_24_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_24_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_24_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 24 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_32_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_32_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_32_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 32 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_40_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_40_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_40_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 40 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_64_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_64_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_64_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 64 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_80_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_80_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_80_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 2 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 80 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_8x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_8x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_8x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_12x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_12x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_12x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_16x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_16x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_16x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_8x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_8x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_8x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_12x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_12x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_12x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_16x2_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_16x2_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_16x2_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 3 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_8x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_8x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_8x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_12x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_12x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_12x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_GRU_16x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_GRU_16x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_GRU_16x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "gru" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "gru" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "gru" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_8x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_8x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_8x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 8 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 8 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 8 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_12x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_12x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_12x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 12 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 12 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 12 && model_json.at ("in_shape").back().get<int>() == 3;
}

inline bool is_model_type_ModelType_LSTM_16x3_1 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 1;
}

inline bool is_model_type_ModelType_LSTM_16x3_2 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 2;
}

inline bool is_model_type_ModelType_LSTM_16x3_3 (const nlohmann::json& model_json) {
    const auto& json_layers = model_json.at ("layers");
    return json_layers.size() == 4 && json_layers.at (0).at ("type").get<std::string>() == "lstm" && json_layers.at (0).at ("shape").back().get<int>() == 16 && json_layers.at (1).at ("type").get<std::string>() == "lstm" && json_layers.at (1).at ("shape").back().get<int>() == 16 && json_layers.at (2).at ("type").get<std::string>() == "lstm" && json_layers.at (2).at ("shape").back().get<int>() == 16 && model_json.at ("in_shape").back().get<int>() == 3;
}

/** Samples of silence a recurrent model without a stored initial state needs after reset() (legacy behaviour). */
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
    if (! ok && input_size == 1)
        ok = try_wavenet_model<ModelType_WaveNet_A1_1> (model_json, model);
    if (! ok && input_size == 1)
        ok = try_wavenet_model<ModelType_WaveNet_A2_1> (model_json, model);
    if (! ok && input_size == 1)
        ok = try_wavenet_model<ModelType_WaveNet_A2Nano_1> (model_json, model);
    if (! ok && input_size == 2)
        ok = try_wavenet_model<ModelType_WaveNet_A1_2> (model_json, model);
    if (! ok && input_size == 2)
        ok = try_wavenet_model<ModelType_WaveNet_A2_2> (model_json, model);
    if (! ok && input_size == 2)
        ok = try_wavenet_model<ModelType_WaveNet_A2Nano_2> (model_json, model);
    if (! ok && input_size == 3)
        ok = try_wavenet_model<ModelType_WaveNet_A1_3> (model_json, model);
    if (! ok && input_size == 3)
        ok = try_wavenet_model<ModelType_WaveNet_A2_3> (model_json, model);
    if (! ok && input_size == 3)
        ok = try_wavenet_model<ModelType_WaveNet_A2Nano_3> (model_json, model);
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

inline bool custom_model_creator (const nlohmann::json& model_json, ModelVariantType& model) {
    if (model_is_wavenet (model_json))
        return custom_wavenet_model_creator (model_json, model);
    if (is_model_type_ModelType_GRU_8_1 (model_json)) {
        model.emplace<ModelType_GRU_8_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8_2 (model_json)) {
        model.emplace<ModelType_GRU_8_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8_3 (model_json)) {
        model.emplace<ModelType_GRU_8_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12_1 (model_json)) {
        model.emplace<ModelType_GRU_12_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12_2 (model_json)) {
        model.emplace<ModelType_GRU_12_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12_3 (model_json)) {
        model.emplace<ModelType_GRU_12_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16_1 (model_json)) {
        model.emplace<ModelType_GRU_16_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16_2 (model_json)) {
        model.emplace<ModelType_GRU_16_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16_3 (model_json)) {
        model.emplace<ModelType_GRU_16_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_20_1 (model_json)) {
        model.emplace<ModelType_GRU_20_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_20_2 (model_json)) {
        model.emplace<ModelType_GRU_20_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_20_3 (model_json)) {
        model.emplace<ModelType_GRU_20_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_24_1 (model_json)) {
        model.emplace<ModelType_GRU_24_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_24_2 (model_json)) {
        model.emplace<ModelType_GRU_24_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_24_3 (model_json)) {
        model.emplace<ModelType_GRU_24_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_32_1 (model_json)) {
        model.emplace<ModelType_GRU_32_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_32_2 (model_json)) {
        model.emplace<ModelType_GRU_32_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_32_3 (model_json)) {
        model.emplace<ModelType_GRU_32_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_40_1 (model_json)) {
        model.emplace<ModelType_GRU_40_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_40_2 (model_json)) {
        model.emplace<ModelType_GRU_40_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_40_3 (model_json)) {
        model.emplace<ModelType_GRU_40_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_64_1 (model_json)) {
        model.emplace<ModelType_GRU_64_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_64_2 (model_json)) {
        model.emplace<ModelType_GRU_64_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_64_3 (model_json)) {
        model.emplace<ModelType_GRU_64_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_80_1 (model_json)) {
        model.emplace<ModelType_GRU_80_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_80_2 (model_json)) {
        model.emplace<ModelType_GRU_80_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_80_3 (model_json)) {
        model.emplace<ModelType_GRU_80_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8_1 (model_json)) {
        model.emplace<ModelType_LSTM_8_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8_2 (model_json)) {
        model.emplace<ModelType_LSTM_8_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8_3 (model_json)) {
        model.emplace<ModelType_LSTM_8_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12_1 (model_json)) {
        model.emplace<ModelType_LSTM_12_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12_2 (model_json)) {
        model.emplace<ModelType_LSTM_12_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12_3 (model_json)) {
        model.emplace<ModelType_LSTM_12_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16_1 (model_json)) {
        model.emplace<ModelType_LSTM_16_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16_2 (model_json)) {
        model.emplace<ModelType_LSTM_16_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16_3 (model_json)) {
        model.emplace<ModelType_LSTM_16_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_20_1 (model_json)) {
        model.emplace<ModelType_LSTM_20_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_20_2 (model_json)) {
        model.emplace<ModelType_LSTM_20_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_20_3 (model_json)) {
        model.emplace<ModelType_LSTM_20_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_24_1 (model_json)) {
        model.emplace<ModelType_LSTM_24_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_24_2 (model_json)) {
        model.emplace<ModelType_LSTM_24_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_24_3 (model_json)) {
        model.emplace<ModelType_LSTM_24_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_32_1 (model_json)) {
        model.emplace<ModelType_LSTM_32_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_32_2 (model_json)) {
        model.emplace<ModelType_LSTM_32_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_32_3 (model_json)) {
        model.emplace<ModelType_LSTM_32_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_40_1 (model_json)) {
        model.emplace<ModelType_LSTM_40_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_40_2 (model_json)) {
        model.emplace<ModelType_LSTM_40_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_40_3 (model_json)) {
        model.emplace<ModelType_LSTM_40_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_64_1 (model_json)) {
        model.emplace<ModelType_LSTM_64_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_64_2 (model_json)) {
        model.emplace<ModelType_LSTM_64_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_64_3 (model_json)) {
        model.emplace<ModelType_LSTM_64_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_80_1 (model_json)) {
        model.emplace<ModelType_LSTM_80_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_80_2 (model_json)) {
        model.emplace<ModelType_LSTM_80_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_80_3 (model_json)) {
        model.emplace<ModelType_LSTM_80_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x2_1 (model_json)) {
        model.emplace<ModelType_GRU_8x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x2_2 (model_json)) {
        model.emplace<ModelType_GRU_8x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x2_3 (model_json)) {
        model.emplace<ModelType_GRU_8x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x2_1 (model_json)) {
        model.emplace<ModelType_GRU_12x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x2_2 (model_json)) {
        model.emplace<ModelType_GRU_12x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x2_3 (model_json)) {
        model.emplace<ModelType_GRU_12x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x2_1 (model_json)) {
        model.emplace<ModelType_GRU_16x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x2_2 (model_json)) {
        model.emplace<ModelType_GRU_16x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x2_3 (model_json)) {
        model.emplace<ModelType_GRU_16x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x2_1 (model_json)) {
        model.emplace<ModelType_LSTM_8x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x2_2 (model_json)) {
        model.emplace<ModelType_LSTM_8x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x2_3 (model_json)) {
        model.emplace<ModelType_LSTM_8x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x2_1 (model_json)) {
        model.emplace<ModelType_LSTM_12x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x2_2 (model_json)) {
        model.emplace<ModelType_LSTM_12x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x2_3 (model_json)) {
        model.emplace<ModelType_LSTM_12x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x2_1 (model_json)) {
        model.emplace<ModelType_LSTM_16x2_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x2_2 (model_json)) {
        model.emplace<ModelType_LSTM_16x2_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x2_3 (model_json)) {
        model.emplace<ModelType_LSTM_16x2_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x3_1 (model_json)) {
        model.emplace<ModelType_GRU_8x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x3_2 (model_json)) {
        model.emplace<ModelType_GRU_8x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_8x3_3 (model_json)) {
        model.emplace<ModelType_GRU_8x3_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x3_1 (model_json)) {
        model.emplace<ModelType_GRU_12x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x3_2 (model_json)) {
        model.emplace<ModelType_GRU_12x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_12x3_3 (model_json)) {
        model.emplace<ModelType_GRU_12x3_3>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x3_1 (model_json)) {
        model.emplace<ModelType_GRU_16x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x3_2 (model_json)) {
        model.emplace<ModelType_GRU_16x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_GRU_16x3_3 (model_json)) {
        model.emplace<ModelType_GRU_16x3_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x3_1 (model_json)) {
        model.emplace<ModelType_LSTM_8x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x3_2 (model_json)) {
        model.emplace<ModelType_LSTM_8x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_8x3_3 (model_json)) {
        model.emplace<ModelType_LSTM_8x3_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x3_1 (model_json)) {
        model.emplace<ModelType_LSTM_12x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x3_2 (model_json)) {
        model.emplace<ModelType_LSTM_12x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_12x3_3 (model_json)) {
        model.emplace<ModelType_LSTM_12x3_3>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x3_1 (model_json)) {
        model.emplace<ModelType_LSTM_16x3_1>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x3_2 (model_json)) {
        model.emplace<ModelType_LSTM_16x3_2>();
        return true;
    }
    else if (is_model_type_ModelType_LSTM_16x3_3 (model_json)) {
        model.emplace<ModelType_LSTM_16x3_3>();
        return true;
    }
    model.emplace<NullModel>();
    return false;
}
