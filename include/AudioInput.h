#ifndef AUDIOINPUT_H
#define AUDIOINPUT_H

#include <portaudio.h>
#include <atomic>
#include <vector>
#include "SpscRingBuffer.h"

/**
 * @class AudioInput
 * @brief Captures audio from the default input device (eg. a mic) using PortAudio.
 *
 * The callback downmixes whatever it captures to mono and writes it into a ring buffer, the same way
 * AudioOutput's callback publishes what it just played. So AudioAnalyzer can read from either one
 * without knowing where the audio came from.
 */
class AudioInput{
	private:
		PaStream* stream;			///< Portaudio stream object
		bool paInitialized;			///< Whether Pa_Initialize succeeded, so the destructor only terminates if it did
		SpscRingBuffer<float>* capturedAudio;	///< Mono copy of what was captured goes here for the analyzer (callback is the only writer)
		std::vector<float> monoScratch;		///< Preallocated space for the mono downmix, since the callback can't allocate
		int sampleRate;				///< Sample rate the stream was opened at (the device's default)
		int channels;				///< Number of channels captured (1 or 2)
		std::atomic<int> droppedCount;			///< Times capturedAudio was full, so some samples were thrown away (analyzer fell behind)
		std::atomic<int> deviceOverflowCount;	///< Callbacks where portaudio says input was lost before we got it (callback ran late)

		/// @brief Static callback function required by PortAudio.
		/// Downmixes the captured frames to mono and writes them into capturedAudio
		static int inputCallback( const void *inputBuffer, void *outputBuffer,
						unsigned long framesPerBuffer,
						const PaStreamCallbackTimeInfo* timeInfo,
						PaStreamCallbackFlags statusFlags,
						void *userData );
	public:
		/// @brief Constructor initializes PortAudio and opens an input stream on the default input device,
		/// at that device's default sample rate
		/// @param capturedAudio Ring buffer that gets a mono copy of everything captured, read by AudioAnalyzer
		AudioInput(SpscRingBuffer<float>* capturedAudio);

		/// @brief Destructor stops and closes the stream, and terminates PortAudio
		~AudioInput();

		/// @brief Starts capturing
		/// @return True on success, false on failure
		bool start();

		/// @brief Stops capturing
		/// @return True on success, false on failure
		bool stop();

		/// @brief Checks if the input stream is currently running
		/// @return True if active, false otherwise
		bool isActive() const;

		/// @brief Gets the sample rate the stream was opened at, pass this to AudioAnalyzer
		/// @return Sample rate (Hz), 0 if the stream couldn't be opened
		int getSampleRate() const {return sampleRate;}

		/// @brief Gets how many times samples were dropped because capturedAudio was full, safe to call from any thread
		/// @return Total times samples were dropped
		int getDroppedCount() const {return droppedCount.load(std::memory_order_relaxed);}

		/// @brief Gets how many times portaudio reported lost input, safe to call from any thread
		/// @return Total device overflows
		int getDeviceOverflowCount() const {return deviceOverflowCount.load(std::memory_order_relaxed);}

		// Disable copy constructor and assignment operator
		AudioInput(const AudioInput&) = delete;
		AudioInput& operator=(const AudioInput&) = delete;
};

#endif
