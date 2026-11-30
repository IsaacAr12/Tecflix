#ifndef USUARIOS_ALMACEN_LIDERAZGO_HPP
#define USUARIOS_ALMACEN_LIDERAZGO_HPP

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace tecflix::usuarios {

// Estado del documento de liderazgo (SPEC 17.2):
// {"_id": "user-api", "lider": "A", "epoca": 7, "expira": ISODate(...), "al_dia": ["A", "B"]}
struct EstadoLiderazgo {
    bool soyLider = false;  // la operación que lo devolvió dejó a este nodo como líder
    std::string lider;
    int64_t epoca = 0;
    std::vector<std::string> alDia;

    bool estaAlDia(const std::string& nodo) const { return std::find(alDia.begin(), alDia.end(), nodo) != alDia.end(); }
};

// Dónde se guarda quién es el primario de Usuarios. En producción es MongoDB
// (AlmacenLiderazgoMongo), que ya tiene tres votantes y resuelve las elecciones; MongoDB solo
// guarda quién manda, nunca los usuarios. Las pruebas usan un almacén en memoria.
//
// Todos los métodos lanzan std::exception si no pueden hablar con el almacén.
class IAlmacenLiderazgo {
public:
    virtual ~IAlmacenLiderazgo() = default;

    // Crea el documento si no existe: lider = "", epoca = 0, expira en el pasado, al_dia = nodos.
    virtual void asegurarDocumento(const std::vector<std::string>& nodos) = 0;

    // Operación atómica de 17.2, paso 1: renueva el lease si `nodo` ya es líder, o lo toma (con
    // epoca + 1) si venció y `nodo` está en al_dia. El vencimiento lo calcula el almacén con su
    // propia hora. Devuelve el estado después de intentarlo.
    virtual EstadoLiderazgo renovar(const std::string& nodo, int64_t leaseMilisegundos) = 0;

    // Estado actual, sin cambiarlo (soyLider = lider == nodo).
    virtual EstadoLiderazgo leer(const std::string& nodo) = 0;

    // Cambios a al_dia, condicionales a que el líder y la época sigan siendo esos (un primario
    // viejo nunca modifica el documento del nuevo). Devuelven false si la condición no se cumplió.
    virtual bool quitarDeAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) = 0;
    virtual bool agregarAAlDia(const std::string& nodo, const std::string& lider, int64_t epoca) = 0;

    // Vence el lease ya (al apagar el primario de forma ordenada), si sigue siendo de ese líder y época.
    virtual void liberar(const std::string& lider, int64_t epoca) = 0;
};

}  // namespace tecflix::usuarios

#endif  // USUARIOS_ALMACEN_LIDERAZGO_HPP
