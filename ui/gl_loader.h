#ifndef GL_LOADER_H
#define GL_LOADER_H

// Mini-chargeur OpenGL moderne, sans aucune librairie (ni GLAD ni GLEW).
// Windows ne livre que l'OpenGL 1.1 dans opengl32.dll ; tout le reste
// (shaders, buffers, VAO...) doit etre recupere a l'execution via
// wglGetProcAddress. C'est exactement ce que fait ce fichier.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>     // base 1.1 : GLuint, GLenum, GLfloat, GLsizei, GL_TRIANGLES...
#include <stddef.h>    // ptrdiff_t

// Types absents de la gl.h 1.1 de Windows.
typedef char       GLchar;
typedef ptrdiff_t  GLsizeiptr;
typedef ptrdiff_t  GLintptr;

// Constantes OpenGL modernes (valeurs officielles Khronos).
#define GL_FRAGMENT_SHADER  0x8B30
#define GL_VERTEX_SHADER    0x8B31
#define GL_COMPILE_STATUS   0x8B81
#define GL_LINK_STATUS      0x8B82
#define GL_INFO_LOG_LENGTH  0x8B84
#define GL_ARRAY_BUFFER     0x8892
#define GL_STATIC_DRAW      0x88E4
#define GL_DYNAMIC_DRAW     0x88E8
#define GL_CLAMP_TO_EDGE    0x812F
#define GL_R8               0x8229
#define GL_TEXTURE0         0x84C0

// Signatures (typedefs) des fonctions qu'on va charger.
typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum type);
typedef void   (APIENTRY *PFN_glShaderSource)(GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length);
typedef void   (APIENTRY *PFN_glCompileShader)(GLuint shader);
typedef void   (APIENTRY *PFN_glGetShaderiv)(GLuint shader, GLenum pname, GLint *params);
typedef void   (APIENTRY *PFN_glGetShaderInfoLog)(GLuint shader, GLsizei bufSize, GLsizei *length, GLchar *infoLog);
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void   (APIENTRY *PFN_glAttachShader)(GLuint program, GLuint shader);
typedef void   (APIENTRY *PFN_glLinkProgram)(GLuint program);
typedef void   (APIENTRY *PFN_glGetProgramiv)(GLuint program, GLenum pname, GLint *params);
typedef void   (APIENTRY *PFN_glGetProgramInfoLog)(GLuint program, GLsizei bufSize, GLsizei *length, GLchar *infoLog);
typedef void   (APIENTRY *PFN_glUseProgram)(GLuint program);
typedef void   (APIENTRY *PFN_glDeleteShader)(GLuint shader);
typedef void   (APIENTRY *PFN_glGenBuffers)(GLsizei n, GLuint *buffers);
typedef void   (APIENTRY *PFN_glBindBuffer)(GLenum target, GLuint buffer);
typedef void   (APIENTRY *PFN_glBufferData)(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
typedef void   (APIENTRY *PFN_glGenVertexArrays)(GLsizei n, GLuint *arrays);
typedef void   (APIENTRY *PFN_glBindVertexArray)(GLuint array);
typedef void   (APIENTRY *PFN_glEnableVertexAttribArray)(GLuint index);
typedef void   (APIENTRY *PFN_glVertexAttribPointer)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer);
typedef void   (APIENTRY *PFN_glVertexAttribDivisor)(GLuint index, GLuint divisor);
typedef void   (APIENTRY *PFN_glDrawArraysInstanced)(GLenum mode, GLint first, GLsizei count, GLsizei instancecount);
typedef GLint  (APIENTRY *PFN_glGetUniformLocation)(GLuint program, const GLchar *name);
typedef void   (APIENTRY *PFN_glUniform1f)(GLint location, GLfloat v0);
typedef void   (APIENTRY *PFN_glUniform2f)(GLint location, GLfloat v0, GLfloat v1);
typedef void   (APIENTRY *PFN_glActiveTexture)(GLenum texture);
typedef void   (APIENTRY *PFN_glUniform1i)(GLint location, GLint v0);

// Les pointeurs globaux (definis dans gl_loader.c).
extern PFN_glCreateShader            glCreateShader;
extern PFN_glShaderSource            glShaderSource;
extern PFN_glCompileShader           glCompileShader;
extern PFN_glGetShaderiv             glGetShaderiv;
extern PFN_glGetShaderInfoLog        glGetShaderInfoLog;
extern PFN_glCreateProgram           glCreateProgram;
extern PFN_glAttachShader            glAttachShader;
extern PFN_glLinkProgram             glLinkProgram;
extern PFN_glGetProgramiv            glGetProgramiv;
extern PFN_glGetProgramInfoLog       glGetProgramInfoLog;
extern PFN_glUseProgram              glUseProgram;
extern PFN_glDeleteShader            glDeleteShader;
extern PFN_glGenBuffers              glGenBuffers;
extern PFN_glBindBuffer              glBindBuffer;
extern PFN_glBufferData              glBufferData;
extern PFN_glGenVertexArrays         glGenVertexArrays;
extern PFN_glBindVertexArray         glBindVertexArray;
extern PFN_glEnableVertexAttribArray glEnableVertexAttribArray;
extern PFN_glVertexAttribPointer     glVertexAttribPointer;
extern PFN_glVertexAttribDivisor     glVertexAttribDivisor;
extern PFN_glDrawArraysInstanced     glDrawArraysInstanced;
extern PFN_glGetUniformLocation      glGetUniformLocation;
extern PFN_glUniform1f               glUniform1f;
extern PFN_glUniform2f               glUniform2f;
extern PFN_glActiveTexture           glActiveTexture;
extern PFN_glUniform1i               glUniform1i;

// A appeler une fois, APRES que le contexte GL est courant.
void gl_load_functions(void);

#endif // GL_LOADER_H
