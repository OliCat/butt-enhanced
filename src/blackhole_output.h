#ifndef BLACKHOLE_OUTPUT_H
#define BLACKHOLE_OUTPUT_H

#ifdef __APPLE__

#include <CoreAudio/CoreAudio.h>
#include <AudioToolbox/AudioToolbox.h>
#include <AudioUnit/AudioUnit.h>
#include <vector>
#include <mutex>
#include <atomic>
#include <samplerate.h>
#include "ringbuffer.h"

class BlackHoleOutput {
public:
    BlackHoleOutput();
    ~BlackHoleOutput();
    
    // Initialiser la sortie BlackHole
    bool initialize(int sample_rate = 48000, int channels = 2);
    
    // Envoyer des données audio vers BlackHole
    bool send(const float* audio_data, int num_frames);
    
    // Envoyer des données audio depuis un buffer interleaved
    bool sendInterleaved(const float* audio_data, int num_frames);
    
    // Vérifier si BlackHole est initialisé
    bool isInitialized() const { return initialized_; }
    
    // Fermer la sortie BlackHole
    void close();

    // État de l'asservissement d'horloge, pour l'interface
    double clockPpm() const { return clock_ppm_; }
    double reserveMs() const { return reserve_ms_; }
    unsigned underruns() const { return underruns_; }

private:
    AudioUnit output_unit_;
    bool initialized_;
    bool audio_started_;  // 🔧 NOUVEAU: Indique si l'AudioUnit a démarré
    int sample_rate_;
    int channels_;
    
    // Ring buffer pour stocker les données audio
    // Note: Le ring buffer a son propre mutex interne, pas besoin de mutex externe
    ringbuf_t audio_ringbuffer_;
    
    // 🔧 OPTIMISATION: Buffers pré-alloués pour éviter les allocations dans le callback temps-réel
    std::vector<float> render_buffer_;          // Buffer de conversion interleaved
    std::vector<char> temp_read_buffer_;        // Buffer temporaire de lecture
    UInt32 max_frames_per_callback_;            // Taille maximale des buffers
    
    // La console donne le rythme des données reçues, le Mac celui de BlackHole.
    // Un rééchantillonnage infime (quelques ppm) compense l'écart : sans lui, la
    // réserve finit par s'épuiser (en 7 h à 18 ppm) et des trous apparaissent.
    SRC_STATE* resampler_;
    std::vector<float> resampled_;
    double level_avg_ms_;       // réserve moyenne, -1 si pas encore mesurée
    double drift_ppm_;          // écart appris
    std::atomic<double> clock_ppm_;
    std::atomic<double> reserve_ms_;
    std::atomic<unsigned> underruns_;
    const float* matchClock(const float* audio_data, int* num_frames);

    // Trouver l'ID du périphérique BlackHole
    AudioDeviceID findBlackHoleDevice();
    
    // Callback pour le rendu audio
    static OSStatus renderCallback(
        void* inRefCon,
        AudioUnitRenderActionFlags* ioActionFlags,
        const AudioTimeStamp* inTimeStamp,
        UInt32 inBusNumber,
        UInt32 inNumberFrames,
        AudioBufferList* ioData
    );
    
    // Méthode instance pour le callback
    OSStatus render(
        AudioUnitRenderActionFlags* ioActionFlags,
        const AudioTimeStamp* inTimeStamp,
        UInt32 inBusNumber,
        UInt32 inNumberFrames,
        AudioBufferList* ioData
    );
};

#endif // __APPLE__

#endif // BLACKHOLE_OUTPUT_H

