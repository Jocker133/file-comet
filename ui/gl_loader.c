#include "gl_loader.h"
#include <assert.h>

// Definition (une seule fois) de chaque pointeur de fonction.
PFN_glCreateShader            glCreateShader            = NULL;
PFN_glShaderSource            glShaderSource            = NULL;
PFN_glCompileShader           glCompileShader           = NULL;
PFN_glGetShaderiv             glGetShaderiv             = NULL;
PFN_glGetShaderInfoLog        glGetShaderInfoLog        = NULL;
PFN_glCreateProgram           glCreateProgram           = NULL;
PFN_glAttachShader            glAttachShader            = NULL;
PFN_glLinkProgram             glLinkProgram             = NULL;
PFN_glGetProgramiv            glGetProgramiv            = NULL;
PFN_glGetProgramInfoLog       glGetProgramInfoLog       = NULL;
PFN_glUseProgram              glUseProgram              = NULL;
PFN_glDeleteShader            glDeleteShader            = NULL;
PFN_glGenBuffers              glGenBuffers              = NULL;
PFN_glBindBuffer              glBindBuffer              = NULL;
PFN_glBufferData              glBufferData              = NULL;
PFN_glGenVertexArrays         glGenVertexArrays         = NULL;
PFN_glBindVertexArray         glBindVertexArray         = NULL;
PFN_glEnableVertexAttribArray glEnableVertexAttribArray = NULL;
PFN_glVertexAttribPointer     glVertexAttribPointer     = NULL;
PFN_glVertexAttribDivisor     glVertexAttribDivisor     = NULL;
PFN_glDrawArraysInstanced     glDrawArraysInstanced     = NULL;
PFN_glGetUniformLocation      glGetUniformLocation      = NULL;
PFN_glUniform1f               glUniform1f               = NULL;
PFN_glUniform2f               glUniform2f               = NULL;
PFN_glActiveTexture           glActiveTexture           = NULL;
PFN_glUniform1i               glUniform1i               = NULL;

// Charge un pointeur par son nom, et plante clairement s'il manque.
#define LOAD(type, name)                                              \
    name = (type)wglGetProcAddress(#name);                            \
    assert(name != NULL && "fonction OpenGL introuvable: " #name)

void gl_load_functions(void) {
    LOAD(PFN_glCreateShader,            glCreateShader);
    LOAD(PFN_glShaderSource,            glShaderSource);
    LOAD(PFN_glCompileShader,           glCompileShader);
    LOAD(PFN_glGetShaderiv,             glGetShaderiv);
    LOAD(PFN_glGetShaderInfoLog,        glGetShaderInfoLog);
    LOAD(PFN_glCreateProgram,           glCreateProgram);
    LOAD(PFN_glAttachShader,            glAttachShader);
    LOAD(PFN_glLinkProgram,             glLinkProgram);
    LOAD(PFN_glGetProgramiv,            glGetProgramiv);
    LOAD(PFN_glGetProgramInfoLog,       glGetProgramInfoLog);
    LOAD(PFN_glUseProgram,              glUseProgram);
    LOAD(PFN_glDeleteShader,            glDeleteShader);
    LOAD(PFN_glGenBuffers,              glGenBuffers);
    LOAD(PFN_glBindBuffer,              glBindBuffer);
    LOAD(PFN_glBufferData,              glBufferData);
    LOAD(PFN_glGenVertexArrays,         glGenVertexArrays);
    LOAD(PFN_glBindVertexArray,         glBindVertexArray);
    LOAD(PFN_glEnableVertexAttribArray, glEnableVertexAttribArray);
    LOAD(PFN_glVertexAttribPointer,     glVertexAttribPointer);
    LOAD(PFN_glVertexAttribDivisor,     glVertexAttribDivisor);
    LOAD(PFN_glDrawArraysInstanced,     glDrawArraysInstanced);
    LOAD(PFN_glGetUniformLocation,      glGetUniformLocation);
    LOAD(PFN_glUniform1f,               glUniform1f);
    LOAD(PFN_glUniform2f,               glUniform2f);
    LOAD(PFN_glActiveTexture,           glActiveTexture);
    LOAD(PFN_glUniform1i,               glUniform1i);
}
