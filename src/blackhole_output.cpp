#include "blackhole_output.h"
#include <iostream>
#include <cstring>
#include <cmath>
#include <algorithm>

BlackHoleOutput::BlackHoleOutput()
    : output_unit_(nullptr)
    , initialized_(false)
    , audio_started_(false)
    , sample_rate_(48000)
    , channels_(2)
    , max_frames_per_callback_(0)
    , resampler_(nullptr)
    , level_avg_ms_(-1.0)
    , drift_ppm_(0.0)
    , clock_ppm_(0.0)
    , reserve_ms_(0.0)
    , underruns_(0)
{
    memset(&audio_ringbuffer_, 0, sizeof(audio_ringbuffer_));
}

BlackHoleOutput::~BlackHoleOutput() {
    close();
}

AudioDeviceID BlackHoleOutput::findBlackHoleDevice() {
    AudioDeviceID device_id = 0;
    UInt32 property_size = 0;
    
    // Obtenir le nombre de périphériques audio
    AudioObjectPropertyAddress property_address = {
        kAudioHardwarePropertyDevices,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    
    OSStatus status = AudioObjectGetPropertyDataSize(
        kAudioObjectSystemObject,
        &property_address,
        0,
        nullptr,
        &property_size
    );
    
    if (status != noErr) {
        return 0;
    }
    
    UInt32 num_devices = property_size / sizeof(AudioDeviceID);
    std::vector<AudioDeviceID> devices(num_devices);
    
    status = AudioObjectGetPropertyData(
        kAudioObjectSystemObject,
        &property_address,
        0,
        nullptr,
        &property_size,
        devices.data()
    );
    
    if (status != noErr) {
        return 0;
    }
    
    // Chercher BlackHole dans la liste des périphériques
    for (UInt32 i = 0; i < num_devices; i++) {
        CFStringRef device_name = nullptr;
        property_address.mSelector = kAudioObjectPropertyName;
        property_address.mScope = kAudioObjectPropertyScopeGlobal;
        property_size = sizeof(CFStringRef);
        
        status = AudioObjectGetPropertyData(
            devices[i],
            &property_address,
            0,
            nullptr,
            &property_size,
            &device_name
        );
        
        if (status == noErr && device_name) {
            char name_cstr[256];
            CFStringGetCString(device_name, name_cstr, sizeof(name_cstr), kCFStringEncodingUTF8);
            
            if (strstr(name_cstr, "BlackHole") != nullptr) {
                device_id = devices[i];
                CFRelease(device_name);
                break;
            }
            
            CFRelease(device_name);
        }
    }
    
    return device_id;
}

bool BlackHoleOutput::initialize(int sample_rate, int channels) {
    if (initialized_) {
        close();
    }
    
    sample_rate_ = sample_rate;
    channels_ = channels;
    
    // Trouver le périphérique BlackHole
    AudioDeviceID blackhole_id = findBlackHoleDevice();
    if (blackhole_id == 0) {
        std::cerr << "❌ BlackHole non trouvé. Installez-le avec: brew install blackhole-2ch" << std::endl;
        return false;
    }
    
    // Créer un AudioComponent pour la sortie
    AudioComponentDescription desc = {
        .componentType = kAudioUnitType_Output,
        .componentSubType = kAudioUnitSubType_HALOutput,
        .componentManufacturer = kAudioUnitManufacturer_Apple,
        .componentFlags = 0,
        .componentFlagsMask = 0
    };
    
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp) {
        std::cerr << "❌ AudioComponent non trouvé" << std::endl;
        return false;
    }
    
    OSStatus status = AudioComponentInstanceNew(comp, &output_unit_);
    if (status != noErr) {
        std::cerr << "❌ Erreur création AudioComponent: " << status << std::endl;
        return false;
    }
    
    // Activer la sortie (output)
    UInt32 enable_io = 1;
    status = AudioUnitSetProperty(
        output_unit_,
        kAudioOutputUnitProperty_EnableIO,
        kAudioUnitScope_Output,
        0, // Output element
        &enable_io,
        sizeof(enable_io)
    );
    
    if (status != noErr) {
        std::cerr << "❌ Erreur activation I/O: " << status << std::endl;
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // Sélectionner BlackHole comme périphérique
    status = AudioUnitSetProperty(
        output_unit_,
        kAudioOutputUnitProperty_CurrentDevice,
        kAudioUnitScope_Global,
        0,
        &blackhole_id,
        sizeof(blackhole_id)
    );
    
    if (status != noErr) {
        std::cerr << "❌ Erreur sélection périphérique: " << status << std::endl;
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // Obtenir le format du périphérique BlackHole
    AudioStreamBasicDescription device_format;
    UInt32 property_size = sizeof(device_format);
    AudioObjectPropertyAddress property_address = {
        kAudioDevicePropertyStreamFormat,
        kAudioDevicePropertyScopeOutput,
        0
    };
    
    status = AudioObjectGetPropertyData(
        blackhole_id,
        &property_address,
        0,
        nullptr,
        &property_size,
        &device_format
    );
    
    if (status != noErr) {
        std::cerr << "⚠️  Impossible d'obtenir le format du périphérique, utilisation du format par défaut" << std::endl;
        // Utiliser un format par défaut si on ne peut pas obtenir le format du périphérique
        device_format.mSampleRate = static_cast<Float64>(sample_rate_);
        device_format.mFormatID = kAudioFormatLinearPCM;
        device_format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
        device_format.mBytesPerPacket = sizeof(float);
        device_format.mFramesPerPacket = 1;
        device_format.mBytesPerFrame = sizeof(float);
        device_format.mChannelsPerFrame = static_cast<UInt32>(channels_);
        device_format.mBitsPerChannel = 32;
    } else {
        std::cerr << "✅ Format du périphérique BlackHole: sample_rate=" << device_format.mSampleRate 
                  << ", channels=" << device_format.mChannelsPerFrame 
                  << ", format_flags=0x" << std::hex << device_format.mFormatFlags << std::dec << std::endl;
        
        // Ajuster le sample rate et le nombre de canaux si nécessaire
        if (device_format.mSampleRate != static_cast<Float64>(sample_rate_)) {
            std::cerr << "⚠️  Sample rate mismatch: périphérique=" << device_format.mSampleRate 
                      << ", demandé=" << sample_rate_ << std::endl;
        }
        if (device_format.mChannelsPerFrame != static_cast<UInt32>(channels_)) {
            std::cerr << "⚠️  Channel count mismatch: périphérique=" << device_format.mChannelsPerFrame 
                      << ", demandé=" << channels_ << std::endl;
        }
        
        // Forcer le format à float non-interleaved pour notre usage
        device_format.mSampleRate = static_cast<Float64>(sample_rate_);
        device_format.mFormatID = kAudioFormatLinearPCM;
        device_format.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
        device_format.mBytesPerPacket = sizeof(float);
        device_format.mFramesPerPacket = 1;
        device_format.mBytesPerFrame = sizeof(float);
        device_format.mChannelsPerFrame = static_cast<UInt32>(channels_);
        device_format.mBitsPerChannel = 32;
    }
    
    // Configurer le format audio
    status = AudioUnitSetProperty(
        output_unit_,
        kAudioUnitProperty_StreamFormat,
        kAudioUnitScope_Input,
        0,
        &device_format,
        sizeof(device_format)
    );
    
    if (status != noErr) {
        std::cerr << "❌ Erreur configuration format: " << status << std::endl;
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // Vérifier que le format a été correctement configuré
    AudioStreamBasicDescription actual_format;
    property_size = sizeof(actual_format);
    status = AudioUnitGetProperty(
        output_unit_,
        kAudioUnitProperty_StreamFormat,
        kAudioUnitScope_Input,
        0,
        &actual_format,
        &property_size
    );
    
    if (status == noErr) {
        std::cerr << "✅ Format configuré: sample_rate=" << actual_format.mSampleRate 
                  << ", channels=" << actual_format.mChannelsPerFrame 
                  << ", format_flags=0x" << std::hex << actual_format.mFormatFlags << std::dec << std::endl;
    }
    
    // Définir le callback de rendu
    AURenderCallbackStruct callback_struct;
    callback_struct.inputProc = renderCallback;
    callback_struct.inputProcRefCon = this;
    
    status = AudioUnitSetProperty(
        output_unit_,
        kAudioUnitProperty_SetRenderCallback,
        kAudioUnitScope_Input,
        0,
        &callback_struct,
        sizeof(callback_struct)
    );
    
    if (status != noErr) {
        std::cerr << "❌ Erreur configuration callback: " << status << std::endl;
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // Initialiser l'AudioUnit
    status = AudioUnitInitialize(output_unit_);
    if (status != noErr) {
        std::cerr << "❌ Erreur initialisation AudioUnit: " << status << std::endl;
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // 🔧 OPTIMISATION: Buffer de 1.5 secondes pour latence faible (Whisper Streaming)
    // Un buffer de 1.5s offre un bon compromis entre stabilité et latence faible pour le streaming
    // en temps réel. Suffisant pour absorber les variations de timing sans latence excessive.
    unsigned int buffer_size = sample_rate_ * channels_ * sizeof(float) * 1.5; // 1.5 secondes
    if (rb_init(&audio_ringbuffer_, buffer_size) != 0) {
        std::cerr << "❌ Erreur initialisation ring buffer" << std::endl;
        AudioUnitUninitialize(output_unit_);
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
        return false;
    }
    
    // 🔧 CORRECTION CRITIQUE: Initialiser le buffer avec des zéros propres
    // Le buffer malloc() peut contenir des données résiduelles. On doit le nettoyer
    // pour éviter de lire des "garbage" au premier callback.
    memset(audio_ringbuffer_.buf, 0, buffer_size);
    std::cerr << "✅ BlackHole: Ring buffer initialisé et nettoyé (" << buffer_size << " bytes)" << std::endl;
    
    // 🔧 OPTIMISATION: Pré-allouer les buffers de conversion pour le callback temps-réel
    // Allocation typique maximale: 4096 frames (valeur courante dans les logs)
    max_frames_per_callback_ = 8192; // Prendre une marge de sécurité
    render_buffer_.resize(max_frames_per_callback_ * channels_);
    temp_read_buffer_.resize(max_frames_per_callback_ * channels_ * sizeof(float));
    std::cerr << "✅ BlackHole: Buffers pré-alloués pour " << max_frames_per_callback_ 
              << " frames (" << (temp_read_buffer_.size() / 1024) << " KB)" << std::endl;
    
    // 🔧 CORRECTION CRITIQUE: NE PAS démarrer l'AudioUnit maintenant !
    // On va le démarrer dans send() quand on aura des vraies données audio.
    // Cela évite de lire du silence au démarrage.
    audio_started_ = false;

    int src_error = 0;
    resampler_ = src_new(SRC_SINC_BEST_QUALITY, channels_, &src_error);
    if (!resampler_) {
        std::cerr << "⚠️  BlackHole: pas de compensation d'horloge: " << src_strerror(src_error) << std::endl;
    }
    level_avg_ms_ = -1.0;
    drift_ppm_ = 0.0;
    clock_ppm_ = 0.0;
    reserve_ms_ = 0.0;

    std::cerr << "✅ BlackHole: AudioUnit prêt (sera démarré au premier envoi de données)" << std::endl;
    
    initialized_ = true;
    std::cout << "✅ BlackHole initialisé pour Whisper Streaming (sample_rate: " << sample_rate_ 
              << ", channels: " << channels_ << ", buffer_size=" << buffer_size << " bytes)" << std::endl;
    
    return true;
}

OSStatus BlackHoleOutput::renderCallback(
    void* inRefCon,
    AudioUnitRenderActionFlags* ioActionFlags,
    const AudioTimeStamp* inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList* ioData
) {
    BlackHoleOutput* self = static_cast<BlackHoleOutput*>(inRefCon);
    return self->render(ioActionFlags, inTimeStamp, inBusNumber, inNumberFrames, ioData);
}

OSStatus BlackHoleOutput::render(
    AudioUnitRenderActionFlags* ioActionFlags,
    const AudioTimeStamp* inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList* ioData
) {
    // 🔧 CORRECTION: Le ring buffer a son propre mutex interne, donc nous n'avons pas besoin
    // de notre propre mutex. Cela évite les deadlocks et améliore les performances.
    // Le thread audio a la priorité et le mutex interne du ring buffer est optimisé.
    
    static int render_count = 0;
    static float last_samples[2] = {0.0f, 0.0f}; // Derniers échantillons pour fade-out
    static bool was_underrun = false;
    
    // Vérifier que le nombre de buffers correspond au nombre de canaux
    if (ioData->mNumberBuffers != static_cast<UInt32>(channels_)) {
        for (UInt32 ch = 0; ch < ioData->mNumberBuffers; ch++) {
            memset(ioData->mBuffers[ch].mData, 0, ioData->mBuffers[ch].mDataByteSize);
        }
        return noErr;
    }
    
    // Calculer la taille des données nécessaires
    size_t required_bytes = inNumberFrames * channels_ * sizeof(float);
    int filled = rb_filled(&audio_ringbuffer_);
    
    size_t min_buffer_level = required_bytes * 2;
    bool is_underrun = (filled < static_cast<int>(required_bytes));
    bool is_low_buffer = (filled < static_cast<int>(min_buffer_level));
    
    if (is_underrun) {
        if (!was_underrun) underruns_++;
        std::fill(render_buffer_.begin(), render_buffer_.begin() + (inNumberFrames * channels_), 0.0f);
        
        if (filled > 0) {
            unsigned int bytes_to_read = (filled < static_cast<int>(required_bytes)) ? filled : required_bytes;
            rb_read_len(&audio_ringbuffer_, 
                       reinterpret_cast<char*>(render_buffer_.data()), 
                       bytes_to_read);
        }
        
        // Fade-out progressif pour éviter les clics
        if (!was_underrun && filled > 0) {
            int available_frames = filled / (channels_ * sizeof(float));
            int fade_frames = (available_frames < 10) ? available_frames : 10;
            for (int i = 0; i < fade_frames; i++) {
                float fade_factor = 1.0f - (float)i / (float)fade_frames;
                for (int ch = 0; ch < channels_; ch++) {
                    int idx = (available_frames - fade_frames + i) * channels_ + ch;
                    if (idx < static_cast<int>(inNumberFrames * channels_)) {
                        render_buffer_[idx] *= fade_factor;
                    }
                }
            }
        }
        
        // Convertir interleaved vers non-interleaved avec fade-out (optimisé par canal)
        for (int ch = 0; ch < channels_; ch++) {
            float* channel_data = static_cast<float*>(ioData->mBuffers[ch].mData);
            
            for (UInt32 frame = 0; frame < inNumberFrames; frame++) {
                float sample = render_buffer_[frame * channels_ + ch];
                
                if (is_underrun && frame >= (inNumberFrames - 10)) {
                    float fade_factor = 1.0f - (float)(frame - (inNumberFrames - 10)) / 10.0f;
                    sample *= fade_factor;
                }
                
                channel_data[frame] = sample;
                
                if (frame >= inNumberFrames - 1) {
                    last_samples[ch] = sample;
                }
            }
        }
        
        was_underrun = true;
        return noErr;
    }
    
    // Buffer suffisant - lecture normale
    was_underrun = false;
    
    if (inNumberFrames > max_frames_per_callback_) {
        for (UInt32 ch = 0; ch < ioData->mNumberBuffers; ch++) {
            memset(ioData->mBuffers[ch].mData, 0, ioData->mBuffers[ch].mDataByteSize);
        }
        return noErr;
    }
    
    unsigned int bytes_read = 0;
    unsigned int bytes_read_result = rb_read_len(&audio_ringbuffer_, temp_read_buffer_.data(), required_bytes);
    
    if (bytes_read_result > 0) {
        bytes_read = bytes_read_result;
        memcpy(render_buffer_.data(), temp_read_buffer_.data(), bytes_read);
    }
    
    // Si on n'a pas lu assez de données, remplir avec fade depuis les derniers échantillons
    if (bytes_read < required_bytes) {
        int missing_bytes = required_bytes - bytes_read;
        int missing_frames = missing_bytes / (channels_ * sizeof(float));
        int start_frame = bytes_read / (channels_ * sizeof(float));
        
        for (int i = 0; i < missing_frames; i++) {
            float fade_factor = 1.0f - (float)i / (float)missing_frames;
            for (int ch = 0; ch < channels_; ch++) {
                int idx = (start_frame + i) * channels_ + ch;
                if (idx < static_cast<int>(render_buffer_.size())) {
                    render_buffer_[idx] = last_samples[ch] * fade_factor;
                }
            }
        }
    }
    
    // 🔧 OPTIMISATION: Conversion interleaved→non-interleaved optimisée par canal
    // Traiter par canal améliore la localité du cache CPU (meilleure performance)
    float max_output = 0.0f;
    
    for (int ch = 0; ch < channels_; ch++) {
        float* channel_data = static_cast<float*>(ioData->mBuffers[ch].mData);
        
        // Traiter toutes les frames pour ce canal d'un coup (meilleure localité cache)
        for (UInt32 frame = 0; frame < inNumberFrames; frame++) {
            float sample = render_buffer_[frame * channels_ + ch];
            
            // 🔧 Vérification de validité pour éviter les valeurs NaN ou infinies
            if (!std::isfinite(sample)) {
                sample = 0.0f;
            }
            
            // 🔧 Limitation douce pour éviter la distorsion
            if (sample > 1.0f) sample = 1.0f;
            if (sample < -1.0f) sample = -1.0f;
            
            channel_data[frame] = sample;
            
            // Sauvegarder le dernier échantillon de chaque canal
            if (frame >= inNumberFrames - 1) {
                last_samples[ch] = sample;
            }
            
            // Calculer l'amplitude maximale
            float abs_val = fabs(sample);
            if (abs_val > max_output) {
                max_output = abs_val;
            }
        }
    }
    
    if (render_count < 3) {
        int new_filled = rb_filled(&audio_ringbuffer_);
        std::cerr << "✅ BlackHole::render: Copied " << inNumberFrames << " frames, max=" 
                  << max_output << ", remaining=" << new_filled << " bytes" << std::endl;
    }
    
    return noErr;
}

const float* BlackHoleOutput::matchClock(const float* audio_data, int* num_frames) {
    if (!resampler_) {
        return audio_data;
    }

    double pace_ppm = 0.0;
    if (audio_started_) {
        const double block_ms = 1000.0 * *num_frames / sample_rate_;
        const double target_ms = std::max(250.0, 500.0 - block_ms);
        const double level_ms = 1000.0 * rb_filled(&audio_ringbuffer_) / (sample_rate_ * channels_ * sizeof(float));

        // Moyenne sur 5 s environ : le niveau saute d'un bloc à chaque lecture
        if (level_avg_ms_ < 0) level_avg_ms_ = level_ms;
        level_avg_ms_ += (level_ms - level_avg_ms_) * std::min(1.0, block_ms / 5000.0);

        // Correction très lente : la hauteur du son ne bouge jamais audiblement
        const double error_ms = level_avg_ms_ - target_ms;
        if (fabs(error_ms) < 65.0) {
            drift_ppm_ += 0.00625 * error_ms * block_ms / 1000.0;
        }
        drift_ppm_ = std::max(-300.0, std::min(300.0, drift_ppm_));
        pace_ppm = std::max(-300.0, std::min(300.0, drift_ppm_ + 5.0 * error_ms));
        clock_ppm_ = drift_ppm_;
        reserve_ms_ = level_avg_ms_;
    }

    resampled_.resize((*num_frames + 64) * 2 * channels_);
    SRC_DATA d;
    memset(&d, 0, sizeof(d));
    d.data_in = const_cast<float*>(audio_data);
    d.data_out = resampled_.data();
    d.input_frames = *num_frames;
    d.output_frames = (*num_frames + 64) * 2;
    d.src_ratio = 1.0 - pace_ppm * 1e-6; // réserve trop pleine : produire un peu moins
    if (src_process(resampler_, &d) != 0) {
        return audio_data;
    }
    *num_frames = static_cast<int>(d.output_frames_gen);
    return resampled_.data();
}

bool BlackHoleOutput::send(const float* audio_data, int num_frames) {
    if (!initialized_ || !output_unit_) {
        static int error_count = 0;
        if (error_count++ < 5) {
            std::cerr << "BlackHole::send: Not initialized or output_unit_ is null!" << std::endl;
        }
        return false;
    }
    
    // Vérifier que les données ne sont pas toutes à zéro (silence)
    bool has_audio = false;
    float max_amplitude = 0.0f;
    for (int i = 0; i < num_frames * channels_; i++) {
        float abs_val = fabs(audio_data[i]);
        if (abs_val > max_amplitude) {
            max_amplitude = abs_val;
        }
        if (abs_val > 0.0001f) {
            has_audio = true;
        }
    }
    
    audio_data = matchClock(audio_data, &num_frames);
    size_t data_size = num_frames * channels_ * sizeof(float);
    
    // 🔧 CORRECTION: Le ring buffer a son propre mutex interne, donc nous n'avons pas besoin
    // de notre propre mutex. Cela évite les deadlocks et améliore les performances.
    // Vérifier s'il y a assez d'espace dans le ring buffer
    int space = rb_space(&audio_ringbuffer_);
    int filled = rb_filled(&audio_ringbuffer_);
    
    if (space < static_cast<int>(data_size)) {
        // Pas assez d'espace, supprimer les données les plus anciennes
        int to_remove = static_cast<int>(data_size) - space;
        std::vector<char> temp(to_remove);
        rb_read_len(&audio_ringbuffer_, temp.data(), to_remove);
    }
    
    // Écrire directement dans le ring buffer
    int result = rb_write(&audio_ringbuffer_, 
                         const_cast<char*>(reinterpret_cast<const char*>(audio_data)), 
                         static_cast<unsigned int>(data_size));
    
    if (result != 0) {
        return false;
    }
    
    // Démarrer l'AudioUnit dès qu'on a accumulé assez de données (500ms)
    if (!audio_started_ && has_audio) {
        int filled_now = rb_filled(&audio_ringbuffer_);
        int min_data_before_start = sample_rate_ * channels_ * sizeof(float) * 0.5; // 500ms
        
        if (filled_now >= min_data_before_start) {
            float seconds = (float)filled_now / (float)(sample_rate_ * channels_ * sizeof(float));
            
            OSStatus status = AudioOutputUnitStart(output_unit_);
            if (status == noErr) {
                audio_started_ = true;
                std::cerr << "🎵 BlackHole: AudioUnit démarré avec " << filled_now 
                          << " bytes de données (" << seconds << " secondes)" << std::endl;
            } else {
                std::cerr << "❌ BlackHole: Erreur démarrage AudioUnit: " << status << std::endl;
            }
        }
    }
    
    return true;
}

bool BlackHoleOutput::sendInterleaved(const float* audio_data, int num_frames) {
    return send(audio_data, num_frames);
}

void BlackHoleOutput::close() {
    if (output_unit_) {
        if (audio_started_) {
            AudioOutputUnitStop(output_unit_);
            audio_started_ = false;
        }
        AudioUnitUninitialize(output_unit_);
        AudioComponentInstanceDispose(output_unit_);
        output_unit_ = nullptr;
    }
    if (resampler_) {
        src_delete(resampler_);
        resampler_ = nullptr;
    }
    
    // Vider le ring buffer
    {
        // Le ring buffer a son propre mutex interne, pas besoin de notre mutex externe
        rb_clear(&audio_ringbuffer_);
        rb_free(&audio_ringbuffer_);
        memset(&audio_ringbuffer_, 0, sizeof(audio_ringbuffer_));
    }
    
    initialized_ = false;
}

