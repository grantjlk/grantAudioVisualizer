#include "AudioInput.h"
#include <algorithm>
#include <cstdio>

// frames per callback we ask portaudio for, same as AudioOutput. the mono scratch is sized off this
static const int kFramesPerBuffer = 256;

// Constructor
AudioInput::AudioInput(SpscRingBuffer<float>* capturedAudio)
					: stream(nullptr), paInitialized(false), capturedAudio(capturedAudio), monoScratch(kFramesPerBuffer),
					sampleRate(0), channels(0), droppedCount(0), deviceOverflowCount(0)
{
	PaError err = Pa_Initialize();
	if(err != paNoError){
		printf(  "Failed to initialize PortAudio. PortAudio error: %s\n", Pa_GetErrorText( err ) );
		return;
	}
	// only terminate in the destructor if this worked, portaudio counts initialize/terminate calls
	paInitialized = true;

	// unlike playback there's no file telling us the sample rate, so use whatever the mic runs at by default
	// (often 48000 instead of 44100, the analyzer's bucket math takes the rate so that's fine)
	PaDeviceIndex device = Pa_GetDefaultInputDevice();
	if(device == paNoDevice){
		printf(  "No default input device found (is a mic plugged in?)\n" );
		return;
	}
	const PaDeviceInfo* info = Pa_GetDeviceInfo(device);
	if(!info || info->maxInputChannels < 1){
		printf(  "Default input device has no input channels\n" );
		return;
	}
	// stereo at most, the callback averages it down to mono anyway
	int deviceRate = static_cast<int>(info->defaultSampleRate);
	int deviceChannels = std::min(info->maxInputChannels, 2);

	// set before opening since the callback reads channels, but only kept if the open works
	channels = deviceChannels;
	err = Pa_OpenDefaultStream(&stream,
									deviceChannels,   // input channels
									0,          // no output channels, playing the mic back would feed back
									paFloat32,  // 32 bit floating point input
									deviceRate,
									kFramesPerBuffer,	// frames per buffer (can adjust)
									inputCallback, // callback function
									this);      // pass this object as data

	if(err != paNoError){
		printf(  "Failed to open PortAudio input stream. PortAudio error: %s\n", Pa_GetErrorText( err ) );
		stream = nullptr;
		channels = 0;
		return;
	}
	// only report a sample rate once there's a stream that actually runs at it
	sampleRate = deviceRate;
}

// Destructor, stops and closes stream, then shuts down portaudio.
AudioInput::~AudioInput(){
	if(stream){
		Pa_StopStream(stream);
		Pa_CloseStream(stream);
		stream = nullptr;
	}

	if(paInitialized){
		Pa_Terminate();
	}
}

// Static callback function PortAudio calls with each block of captured audio
// (output and timing info aren't used, names commented out so the compiler doesn't warn)
int AudioInput::inputCallback( const void *inputBuffer, void* /*outputBuffer*/,
						unsigned long framesPerBuffer,
						const PaStreamCallbackTimeInfo* /*timeInfo*/,
						PaStreamCallbackFlags statusFlags,
						void *userData )
{
	// Casts userdata back into AudioInput*
	AudioInput* self = static_cast<AudioInput*>(userData);
	const float* in = static_cast<const float*>(inputBuffer);

	// same rules as the output callback: this is portaudio's real time thread, so no locks or
	// allocations, an atomic fetch_add is lock free so it's safe
	if(statusFlags & paInputOverflow){
		self->deviceOverflowCount.fetch_add(1, std::memory_order_relaxed);
	}
	// portaudio can hand us no buffer if input was lost, nothing to analyze then
	// (and nowhere to put it without a capturedAudio, same check as AudioOutput's playedAudio)
	if(!in || !self->capturedAudio){
		return paContinue;
	}

	// chunks of the scratch size, in case portaudio ever hands us more frames than we asked for
	for(unsigned long done = 0; done < framesPerBuffer; ){
		unsigned long frames = std::min(framesPerBuffer - done, static_cast<unsigned long>(self->monoScratch.size()));
		// average the channels, same as the output side (interleaved stereo into the fft reads an octave low)
		for(unsigned long f = 0; f < frames; f++){
			float sum = 0.0f;
			for(int c = 0; c < self->channels; c++){
				sum += in[(done + f) * self->channels + c];
			}
			self->monoScratch[f] = sum / self->channels;
		}
		// if the analyzer fell behind this just drops what doesn't fit, the callback never waits
		size_t written = self->capturedAudio->write(self->monoScratch.data(), frames);
		if(written < frames){
			self->droppedCount.fetch_add(1, std::memory_order_relaxed);
		}
		done += frames;
	}
	// keep capturing until stopped from outside
	return paContinue;
}

// Starts capturing
bool AudioInput::start(){
	if(!stream) return false;

	PaError err = Pa_StartStream(stream);
	if(err != paNoError){
		printf(  "Failed to start PortAudio input stream. PortAudio error: %s\n", Pa_GetErrorText(err) );
		return false;
	}

	return true;
}

// Stops capturing
bool AudioInput::stop(){
	if(!stream) return false;
	// already stopped, so calling it twice is fine
	if(Pa_IsStreamStopped(stream) == 1) return true;
	PaError err = Pa_StopStream(stream);
	if(err != paNoError){
		printf(  "Failed to stop PortAudio input stream. PortAudio error: %s\n", Pa_GetErrorText(err) );
		return false;
	}

	return true;
}

// Returns true if stream is capturing
bool AudioInput::isActive() const{
	if (!stream) return false;
	return Pa_IsStreamActive(stream) == 1;
}
